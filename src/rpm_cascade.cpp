#include "rpm_cascade.h"
#include "config.h"
#include "encoders.h"
#include "rpm_loop.h"
#include "drive.h"
#include "robot_model.h"
#include <esp_timer.h>

namespace
{
const uint8_t RING = 16; // cuentas de los últimos 16 ciclos (80 ms a 200 Hz)
const float CM_PER_TURN = 2.0f * PI * WHEEL_RADIUS_M * 100.0f;

RpmLoop rpmLoop;
float rpmRef = 0;
float accel = 0;
int32_t ringC[RING];
int64_t ringT[RING];
uint32_t cycles = 0;
bool haveOrigin = false;
int32_t c0 = 0;               // cuentas al re-armar (origen de x)
float x = 0, xRef = 0, vRef = 0; // vueltas, vueltas, RPM
float psi = 0, psiRef = 0, rRef = 0, yaw = 0, dL = 0;

float approach(float cur, float target, float step)
{
  if (target > cur + step)
    return cur + step;
  if (target < cur - step)
    return cur - step;
  return target;
}
} // namespace

void rpmCascadeReset()
{
  rpmLoop.reset();
  rpmRef = accel = 0;
  cycles = 0;
  haveOrigin = false;
  x = xRef = vRef = 0;
  psi = psiRef = rRef = dL = 0;
  driveReset();
}

CascadeOutput rpmCascadeStep(const Params &p, float angle, float rate, float yawRate, uint32_t periodMs, float dt)
{
  // --- Medición: cuentas acumuladas de la rueda derecha ---
  int32_t cL, cR;
  encoderCounts(cL, cR);
  const int64_t now = esp_timer_get_time();
  if (!haveOrigin)
  {
    c0 = cR;
    haveOrigin = true;
  }
  ringC[cycles % RING] = cR;
  ringT[cycles % RING] = now;
  uint32_t back = periodMs ? (p.rpmWinMs + periodMs / 2) / periodMs : 1;
  back = constrain(back, 1u, (uint32_t)RING - 1);
  float meas = 0;
  if (cycles >= back)
  {
    const uint8_t k = (cycles - back) % RING;
    const float dtw = (now - ringT[k]) * 1e-6f;
    if (dtw > 0)
      meas = (cR - ringC[k]) / CPR_WHEEL_R / dtw * 60.0f;
  }
  cycles++;
  x = (cR - c0) / CPR_WHEEL_R;

  // --- Conducción: velocidad y giro pedidos, con vencimiento y rampa ---
  float vc, rc;
  driveTargets(xRef, vRef, p.vRefMax, vc, rc);
  rc = constrain(rc, -p.rRefMax, p.rRefMax);
  vRef = approach(vRef, vc, p.vAccel * dt);
  rRef = approach(rRef, rc, 2.0f * p.rRefMax * dt); // de 0 al máximo en 0.5 s
  xRef += vRef / 60.0f * dt;

  // --- Lazo de ángulo con posición y velocidad: aceleración de rueda → RPM deseada ---
  const float e = angle - p.setpointAngle;
  accel = p.cascadeSign * (p.kTheta * e + p.kOmega * rate) + p.kVel * (rpmRef - vRef) + p.kX * (x - xRef);
  const float vMax = rpmLimit(p);
  rpmRef = constrain(rpmRef + accel * dt, -vMax, vMax);

  // --- Lazo de RPM (M2) ---
  // Los parámetros del lazo son los de la batería de la identificación: K sube con el voltaje,
  // así que la prealimentación usa K·s y las ganancias del PI se dividen entre s
  const float s = batteryScale(p);
  const RpmConfig c = {p.rpmKp / s, p.rpmKi / s, (uint8_t)periodMs, p.rpmWinMs, true, p.rpmFfK * s, p.rpmFfB,
                       RPM_I_MAX_DEFAULT, true, p.rpmRefTauMs, RPM_FF_BLEND, false};
  const float u = rpmLoop.step(c, rpmRef, meas, dt);

  // --- Rumbo (M4b): corrección del izquierdo con el giroscopio z ---
  yaw = yawRate;
  psi += yawRate * dt;
  psiRef += rRef * dt;
  dL = p.yawSign * (p.kPsi * (psiRef - psi) + p.kR * (rRef - yawRate));
  dL = constrain(dL, -YAW_DELTA_MAX, YAW_DELTA_MAX);
  return {constrain(u + dL, -PWM_LIMIT, PWM_LIMIT), u};
}

CascadeState rpmCascadeState()
{
  return {accel, rpmRef, rpmLoop.meas, rpmLoop.uF, rpmLoop.uP, rpmLoop.integ, x * CM_PER_TURN, xRef * CM_PER_TURN,
          vRef, psi, psiRef, yaw, dL, 0.0f};
}
