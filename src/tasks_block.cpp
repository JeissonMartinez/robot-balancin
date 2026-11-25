#include "tasks_block.h"
#include "config.h"
#include "encoders.h"
#include "motors.h"
#include "mpu_block.h"
#include "nn_cascade_block.h"
#include "params.h"
#include "rpm_cascade.h"
#include "state_feedback.h"
#include "line_follow.h"
#include <atomic>
#include <esp_timer.h>

static TaskHandle_t taskBalHandle = NULL;
static QueueHandle_t telemetryQueue = NULL;
static const UBaseType_t TELEMETRY_QUEUE_LEN = 25; // 0.5 s a 50 Hz

static std::atomic<int> pauseRequests(0); // pausas pedidas y no liberadas (banco + comandos)
static std::atomic<bool> paused(false);
static std::atomic<bool> estop(false);
static std::atomic<uint32_t> dropped(0);
static std::atomic<uint8_t> fault(0);
static std::atomic<bool> controlling(false); // el control está activo (lo lee loop()) // ControlFault pendiente de avisar (lo lee loop())

static bool usesRpmLoop(ControlStructure s)
{
  return s == ControlStructure::RpmCascade || s == ControlStructure::StateFeedback;
}

// Vigilancia del encoder de una rueda (ver ENC_WATCH_* en config.h)
struct EncoderWatch
{
  // Racha de PWM alto en un mismo sentido
  uint32_t ms = 0;    // tiempo sin cuentas
  int32_t last = 0;   // cuenta de referencia para «sin cuentas»
  int32_t origin = 0; // cuenta al empezar la racha
  int8_t dir = 0;     // sentido del PWM de la racha (0 = sin racha)
  // Ventana larga: PWM medio y recorrido del encoder
  uint32_t winMs = 0;
  float pwmSum = 0;   // Σ|PWM|·ms
  int32_t path = 0;   // Σ|Δcuentas|
  int32_t prev = 0;
  bool havePrev = false;

  void reset()
  {
    ms = 0, dir = 0;
    winMs = 0, pwmSum = 0, path = 0;
    havePrev = false;
  }

  /** @return 0 = bien, 1 = sin pulsos con el motor en marcha, 2 = gira en contra del PWM. */
  uint8_t step(float pwm, int32_t count, uint32_t periodMs)
  {
    // --- Ventana larga: equilibrando quieto el PWM es bajo y cambia de signo todo el tiempo ---
    if (havePrev)
      path += abs(count - prev);
    prev = count;
    havePrev = true;
    pwmSum += fabsf(pwm) * periodMs;
    winMs += periodMs;
    if (winMs >= ENC_WATCH_WINDOW_MS)
    {
      const bool dead = pwmSum / winMs >= ENC_WATCH_MEAN_PWM && path < ENC_WATCH_COUNTS;
      winMs = 0, pwmSum = 0, path = 0;
      if (dead)
        return 1;
    }
    // --- Racha de PWM alto: reacción rápida ---
    const int8_t d = fabsf(pwm) < ENC_WATCH_PWM ? 0 : (pwm > 0 ? 1 : -1);
    if (d != dir)
    {
      dir = d;
      ms = 0;
      last = origin = count;
      return 0;
    }
    if (d == 0)
      return 0;
    if (d * (count - origin) < -ENC_WATCH_REVERSE_COUNTS)
      return 2;
    if (abs(count - last) >= ENC_WATCH_COUNTS)
    {
      ms = 0;
      last = count;
      return 0;
    }
    ms += periodMs;
    return ms >= ENC_WATCH_MS ? 1 : 0;
  }
};

static uint32_t periodFor(ControlStructure s)
{
  return usesRpmLoop(s) ? CASCADE_PERIOD_MS : CONTROL_PERIOD_MS;
}

static void TaskBalanceo(void *pvParameters)
{
  TickType_t period = pdMS_TO_TICKS(CONTROL_PERIOD_MS);
  float nominalDt = CONTROL_PERIOD_MS / 1000.0f;
  uint32_t periodMs = CONTROL_PERIOD_MS;
  uint32_t telAccMs = 0;

  TickType_t lastWake = xTaskGetTickCount();
  int64_t lastUs = esp_timer_get_time();
  bool active = false;
  bool wasPaused = false;
  uint32_t seq = 0;
  EncoderWatch watchL, watchR;

  Params p;
  uint32_t paramsVersion = paramsSnapshot(p);
  uint8_t appliedDlpf = p.mpuDlpfMode;
  ControlStructure appliedStructure = p.structure;
  periodMs = periodFor(p.structure);
  period = pdMS_TO_TICKS(periodMs);
  nominalDt = periodMs / 1000.0f;

  while (true)
  {
    // --- Pausa segura (calibración): se atiende al inicio del ciclo, sin I2C en curso ---
    if (pauseRequests.load() > 0)
    {
      if (!wasPaused)
      {
        stopMotors();
        active = false;
        wasPaused = true;
        paused.store(true);
      }
      vTaskDelay(pdMS_TO_TICKS(5));
      continue;
    }
    if (wasPaused)
    {
      wasPaused = false;
      resetAngleFromAccel();
      resetWheelRPM();
      lastWake = xTaskGetTickCount();
      lastUs = esp_timer_get_time();
      paused.store(false);
      vTaskDelayUntil(&lastWake, period);
    }

    // --- Parámetros del ciclo ---
    uint32_t v = paramsSnapshot(p);
    bool structureChanged = false;
    if (v != paramsVersion)
    {
      paramsVersion = v;
      if (p.mpuDlpfMode != appliedDlpf)
      {
        setMPUFilter(p.mpuDlpfMode);
        appliedDlpf = p.mpuDlpfMode;
      }
      structureChanged = p.structure != appliedStructure;
      appliedStructure = p.structure;
      if (structureChanged)
      {
        periodMs = periodFor(p.structure);
        period = pdMS_TO_TICKS(periodMs);
        nominalDt = periodMs / 1000.0f;
      }
    }

    // --- dt medido ---
    int64_t nowUs = esp_timer_get_time();
    float dt = (nowUs - lastUs) * 1e-6f;
    lastUs = nowUs;
    if (dt <= 0.0f || dt > 5.0f * nominalDt)
      dt = nominalDt;

    const bool stateFb = p.structure == ControlStructure::StateFeedback;
    float angle = updateAngle(dt, stateFb ? SF_ANGLE_FILTER_TAU_S : ANGLE_FILTER_TAU_S);
    mpuLearnYawBias(!active); // deriva del giroscopio z: se aprende con el control apagado
    float rpmL_f, rpmR_f;
    updateWheelRPM(dt, rpmL_f, rpmR_f);

    // --- Seguridad: parada de emergencia, caída / re-armado con histéresis ---
    bool stopNow = estop.load();
    if (active && (stopNow || fabsf(angle) > p.maxAngle))
    {
      active = false;
      stopMotors();
    }
    else if (!active && !stopNow && fabsf(angle) < p.rearmAngle)
    {
      active = true;
      resetCascade(p, angle);
      rpmCascadeReset();
      stateFeedbackReset();
      watchL.reset();
      watchR.reset();
      resetWheelRPM();
      rpmL_f = rpmR_f = 0;
      enableMotors();
    }
    else if (active && structureChanged)
    {
      resetCascade(p, angle);
      rpmCascadeReset();
      stateFeedbackReset();
      watchL.reset();
      watchR.reset();
    }

    controlling.store(active);
    // Seguidor de línea: lee el sensor siempre y, en automático, pone el mando de conducción
    // antes del paso del control
    const LineState line = lineStep(p, active && usesRpmLoop(p.structure), dt);

    float pwm = 0, pwmMotor = 0;
    ControlTerms terms = {};
    CascadeState cs = {};
    const bool rpmCascade = usesRpmLoop(p.structure); // telemetría de RPM, posición y rumbo
    if (active && rpmCascade)
    {
      // La prealimentación del lazo de RPM ya compensa la zona muerta. RpmCascade: el izquierdo
      // recibe el PWM del derecho más la corrección de rumbo. StateFeedback: un lazo por rueda.
      const CascadeOutput out = stateFb ? stateFeedbackStep(p, angle, getAngularRate(), getYawRate(), periodMs, dt)
                                        : rpmCascadeStep(p, angle, getAngularRate(), getYawRate(), periodMs, dt);
      // Telemetría: pwm = derecha; pwmM = izquierda en StateFeedback (en RpmCascade, igual a pwm)
      pwm = out.pwmR;
      pwmMotor = stateFb ? out.pwmL : out.pwmR;
      driveMotorsDifferential(out.pwmL, out.pwmR);
      cs = stateFb ? stateFeedbackState() : rpmCascadeState();
      terms = {cs.uP, cs.uI, 0.0f};

      // Vigilancia de encoders: PWM alto sostenido y sin pulsos → parada y aviso
      int32_t cL, cR;
      encoderCounts(cL, cR);
      const uint8_t badR = watchR.step(out.pwmR, cR, periodMs);
      const uint8_t badL = stateFb ? watchL.step(out.pwmL, cL, periodMs) : 0; // en RpmCascade el izquierdo no se usa
      if (badL || badR)
      {
        active = false;
        stopMotors();
        estop.store(true);
        ControlFault f = badL && badR ? ControlFault::EncoderBoth : (badL ? ControlFault::EncoderLeft : ControlFault::EncoderRight);
        if (badL == 2 || badR == 2)
          f = badL == 2 ? ControlFault::EncoderLeftSign : ControlFault::EncoderRightSign;
        fault.store((uint8_t)f);
      }
    }
    else if (active)
    {
      pwm = cascada(p, angle, getAngularRate(), rpmL_f, rpmR_f, dt);
      pwmMotor = compensateDeadband(pwm, p.pwmDeadband);
      driveMotorsDifferential(pwmMotor, pwmMotor);
      terms = getControlTerms();
    }

    telAccMs += periodMs;
    if (telAccMs >= TELEMETRY_PERIOD_MS)
    {
      telAccMs -= TELEMETRY_PERIOD_MS;
      RobotState state = active ? RobotState::Active : (estop.load() ? RobotState::EStop : RobotState::Idle);
      // ref: θ0 vigente (en StateFeedback incluye la corrección automática, en el convenio del ángulo)
      const float thetaRef = rpmCascade ? p.setpointAngle + p.cascadeSign * cs.trim : getAngleReference();
      Telemetry t = {seq++, millis(), angle, thetaRef, getAngularRate(),
                     pwm, pwmMotor, rpmL_f, rpmR_f, getKpAngle(), dt, terms.p, terms.i, terms.d,
                     cs.rpmRef, cs.accel, cs.rpmMeas, cs.uF, cs.xCm, cs.xRefCm, cs.vRef, cs.psi, cs.psiRef,
                     rpmCascade ? getYawRate() : 0.0f, cs.dL, line.e, line.bits, (uint8_t)line.mode, state};
      if (xQueueSend(telemetryQueue, &t, 0) != pdTRUE)
        dropped.fetch_add(1);
    }

    vTaskDelayUntil(&lastWake, period);
  }
}

void startControlTask()
{
  telemetryQueue = xQueueCreate(TELEMETRY_QUEUE_LEN, sizeof(Telemetry));
  xTaskCreatePinnedToCore(TaskBalanceo, "TaskBalanceo", 10000, NULL, 3, &taskBalHandle, 1);
}

bool pauseControl(uint32_t timeoutMs)
{
  pauseRequests.fetch_add(1);
  uint32_t start = millis();
  while (!paused.load())
  {
    if (millis() - start > timeoutMs)
      return false;
    delay(2);
  }
  return true;
}

void resumeControl()
{
  int n = pauseRequests.load();
  while (n > 0 && !pauseRequests.compare_exchange_weak(n, n - 1))
    ;
}

bool runWithControlPaused(void (*action)())
{
  if (!pauseControl())
  {
    resumeControl();
    return false;
  }
  action();
  resumeControl();
  return true;
}

void setEStop(bool on)
{
  estop.store(on);
}

ControlFault takeControlFault()
{
  return (ControlFault)fault.exchange(0);
}

bool isControlActive()
{
  return controlling.load();
}

bool isEStop()
{
  return estop.load();
}

bool receiveTelemetry(Telemetry &out)
{
  return telemetryQueue && xQueueReceive(telemetryQueue, &out, 0) == pdTRUE;
}

uint32_t droppedTelemetry()
{
  return dropped.load();
}

const char *robotStateName(RobotState s)
{
  switch (s)
  {
  case RobotState::Active:
    return "ACTIVE";
  case RobotState::EStop:
    return "ESTOP";
  default:
    return "IDLE";
  }
}
