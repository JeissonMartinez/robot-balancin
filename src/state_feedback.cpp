#include "state_feedback.h"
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
// Grados de rumbo por vuelta de diferencia entre ruedas (derecha − izquierda)
const float DEG_PER_TURN_DIFF = 360.0f * WHEEL_RADIUS_M / TRACK_WIDTH_M;
// RPM de diferencia por rueda para girar a 1 °/s
const float RPM_PER_DPS = (TRACK_WIDTH_M / 2.0f) / WHEEL_RADIUS_M / 6.0f;

struct Wheel
{
  const WheelModel *m;
  RpmLoop loop;
  int32_t ring[RING];
  int32_t c0;
  float turns; // giro desde que se armó [vueltas]
  float meas;  // RPM en la ventana
};

Wheel wl = {&WHEEL_L}, wr = {&WHEEL_R};
int64_t ringT[RING];
uint32_t cycles = 0;
bool haveOrigin = false;
float v = 0, accel = 0;          // RPM deseada común y aceleración pedida
float x = 0, xRef = 0, vRef = 0; // vueltas, vueltas, RPM
float psi = 0, psiRef = 0, rRef = 0, turn = 0, yaw = 0;
float trim = 0; // corrección de θ0, en el convenio «adelante positivo» [°]

float approach(float cur, float target, float step)
{
  if (target > cur + step)
    return cur + step;
  if (target < cur - step)
    return cur - step;
  return target;
}

// RPM de una rueda con las cuentas de la ventana
void measure(Wheel &w, int32_t c, int64_t now, uint32_t back)
{
  w.ring[cycles % RING] = c;
  w.meas = 0;
  if (cycles >= back)
  {
    const uint8_t k = (cycles - back) % RING;
    const float dtw = (now - ringT[k]) * 1e-6f;
    if (dtw > 0)
      w.meas = (c - w.ring[k]) / w.m->cpr / dtw * 60.0f;
  }
  w.turns = (c - w.c0) / w.m->cpr;
}

// Lazo de RPM de una rueda: el PI y la prealimentación usan la recta del sentido de la consigna
float wheelStep(Wheel &w, const Params &p, float ref, uint32_t periodMs, float dt)
{
  const bool fwd = ref >= 0;
  const float k = (fwd ? w.m->kFwd : w.m->kBack) * batteryScale(p); // K sube con el voltaje de la batería
  const float n0 = fwd ? w.m->n0Fwd : w.m->n0Back;
  const float lTotal = 0.5e-3f * periodMs + 0.5e-3f * p.rpmWinMs;
  const float kp = w.m->tauS / (k * (p.sfLambdaMs * 1e-3f + lTotal));
  const RpmConfig c = {kp, kp / w.m->tauS, (uint8_t)periodMs, p.rpmWinMs, true, k, n0,
                       RPM_I_MAX_DEFAULT, false, 0, RPM_FF_BLEND, false};
  return w.loop.step(c, ref, w.meas, dt);
}
} // namespace

void stateFeedbackReset()
{
  wl.loop.reset();
  wr.loop.reset();
  cycles = 0;
  haveOrigin = false;
  v = accel = 0;
  x = xRef = vRef = 0;
  psi = psiRef = rRef = turn = 0;
  trim = 0;
  driveReset();
}

CascadeOutput stateFeedbackStep(const Params &p, float angle, float rate, float yawRate, uint32_t periodMs, float dt)
{
  // --- Medición: cuentas de las dos ruedas ---
  int32_t cL, cR;
  encoderCounts(cL, cR);
  const int64_t now = esp_timer_get_time();
  if (!haveOrigin)
  {
    wl.c0 = cL;
    wr.c0 = cR;
    haveOrigin = true;
  }
  uint32_t back = periodMs ? (p.rpmWinMs + periodMs / 2) / periodMs : 1;
  back = constrain(back, 1u, (uint32_t)RING - 1);
  ringT[cycles % RING] = now;
  measure(wl, cL, now, back);
  measure(wr, cR, now, back);
  cycles++;
  x = 0.5f * (wl.turns + wr.turns);
  psi = p.yawSign * (wr.turns - wl.turns) * DEG_PER_TURN_DIFF;
  yaw = yawRate;

  // --- Conducción: velocidad y giro pedidos, con vencimiento y rampa ---
  float vc, rc;
  driveTargets(xRef, vRef, p.vRefMax, vc, rc);
  rc = constrain(rc, -p.rRefMax, p.rRefMax);
  vRef = approach(vRef, vc, p.vAccel * dt);
  rRef = approach(rRef, rc, 2.0f * p.rRefMax * dt); // de 0 al máximo en 0.5 s
  xRef += vRef / 60.0f * dt;
  psiRef += rRef * dt;

  // --- Error de posición acotado: lo que sobra se descuenta de la referencia ---
  float ex = x - xRef;
  if (ex > SF_X_ERR_MAX)
  {
    xRef = x - SF_X_ERR_MAX;
    ex = SF_X_ERR_MAX;
  }
  else if (ex < -SF_X_ERR_MAX)
  {
    xRef = x + SF_X_ERR_MAX;
    ex = -SF_X_ERR_MAX;
  }

  // --- Corrección de θ0 con el robot quieto: en contra del error de posición ---
  const bool still = fabsf(vRef) < 0.5f && fabsf(vc) < 0.5f && fabsf(rRef) < 0.5f;
  if (still && p.sfKTrim > 0)
    trim = constrain(trim - p.sfKTrim * ex * dt, -SF_TRIM_MAX, SF_TRIM_MAX);

  // --- Realimentación de estados: aceleración de rueda → RPM deseada ---
  const float theta = p.cascadeSign * (angle - p.setpointAngle) - trim; // adelante positivo
  const float omega = p.cascadeSign * rate;
  accel = p.sfKTheta * theta + p.sfKOmega * omega + p.sfKV * (v - vRef) + p.sfKX * ex;
  const float vMax = rpmLimit(p);
  v = constrain(v + accel * dt, -vMax, vMax);

  // --- Giro: diferencia de RPM entre ruedas, con el rumbo de la odometría ---
  turn = rRef * RPM_PER_DPS + p.sfKPsi * (psiRef - psi);
  turn = constrain(turn, -SF_TURN_MAX_RPM, SF_TURN_MAX_RPM);
  const float d = p.yawSign * turn;

  // --- Lazos de RPM ---
  const float uL = wheelStep(wl, p, v - d, periodMs, dt);
  const float uR = wheelStep(wr, p, v + d, periodMs, dt);
  return {uL, uR};
}

CascadeState stateFeedbackState()
{
  return {accel,
          v,
          0.5f * (wl.meas + wr.meas),
          0.5f * (wl.loop.uF + wr.loop.uF),
          0.5f * (wl.loop.uP + wr.loop.uP),
          0.5f * (wl.loop.integ + wr.loop.integ),
          x * CM_PER_TURN,
          xRef * CM_PER_TURN,
          vRef,
          psi,
          psiRef,
          yaw,
          turn,
          trim};
}
