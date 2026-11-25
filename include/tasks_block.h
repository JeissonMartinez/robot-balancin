/**
 * @file tasks_block.h
 * @brief Tarea FreeRTOS de balanceo, pausa segura, parada de emergencia y telemetría.
 *
 * TaskBalanceo (núcleo 1, prioridad 3, periodo CONTROL_PERIOD_MS; CASCADE_PERIOD_MS en RpmCascade
 * y StateFeedback):
 *  - Periodo fijo con vTaskDelayUntil y dt medido con esp_timer_get_time().
 *  - Al inicio de cada ciclo copia los parámetros activos (paramsSnapshot). Si cambió
 *    el filtro del MPU lo reescribe; si cambió la estructura reinicia el controlador.
 *  - Ángulo (MPU) + RPM (encoders) → cascada(), rpmCascadeStep() o stateFeedbackStep() → PWM.
 *  - Vigilancia de encoders (estructuras con lazo de RPM): PWM alto sostenido sin pulsos →
 *    parada de emergencia y aviso (takeControlFault).
 *  - La telemetría sale cada TELEMETRY_PERIOD_MS (50 Hz) con cualquier periodo de control.
 *  - Seguridad: si |ángulo| > maxAngle apaga motores y deja de ejecutar/entrenar
 *    el controlador; lo reactiva (con estado reiniciado) al volver a |ángulo| < rearmAngle.
 *    Arranca desactivado hasta que el robot se pone vertical.
 *  - Parada de emergencia (setEStop): apaga motores y bloquea el re-armado hasta
 *    setEStop(false).
 *  - No imprime: encola una trama de telemetría por ciclo (receiveTelemetry). Si nadie
 *    la lee a tiempo la trama se descarta; los huecos se ven en `seq`.
 *
 * Pausa: pauseControl() pide a la tarea que se detenga al final de su ciclo (sin
 * suspenderla en medio de una transacción I2C) y espera la confirmación;
 * resumeControl() la reanuda re-sincronizando ángulo y estado. Las pausas se cuentan:
 * la tarea sigue detenida mientras quede alguna sin liberar (p. ej. el banco de motores
 * mantiene la suya mientras otro comando guarda en NVS).
 */
#pragma once
#include <Arduino.h>

enum class RobotState : uint8_t
{
  Idle,   // motores off, esperando |ángulo| < rearmAngle
  Active, // controlando
  EStop   // parada de emergencia, no se re-arma
};

struct Telemetry
{
  uint32_t seq;   // contador de ciclos de control
  uint32_t tMs;   // millis() al tomar la muestra
  float angle;    // [°]
  float angleRef; // ángulo deseado [°]
  float rate;     // velocidad angular [°/s]
  float pwm;      // salida del controlador (RpmCascade y StateFeedback: PWM de la rueda derecha)
  float pwmMotor; // PWM aplicado tras compensar la zona muerta (StateFeedback: PWM de la rueda izquierda)
  float rpmL;
  float rpmR;
  float kp;
  float dt;       // [s]
  float uP, uI, uD; // aporte de cada término al PWM (ver ControlTerms; en RpmCascade: P, I del lazo de RPM)
  // RpmCascade (M3); 0 en las otras estructuras
  float rpmRef;   // RPM deseada
  float accel;    // aceleración de rueda pedida [RPM/s]
  float rpmMeas;  // RPM que mide el lazo de RPM (ventana)
  float uF;       // prealimentación del lazo de RPM [PWM]
  // M4 (RpmCascade); 0 en las otras estructuras
  float xCm, xRefCm; // posición y referencia [cm]
  float vRef;     // velocidad pedida [RPM]
  float psi, psiRef; // rumbo y referencia [°]
  float yawRate;  // ω_z [°/s]
  float dL;       // corrección del izquierdo [PWM] (StateFeedback: diferencia de RPM por rueda)
  // Seguidor de línea (M6)
  float lineE;    // posición de la línea [mm], + derecha
  uint8_t lineBits; // bit i = sensor i en negro (0 = izquierda)
  uint8_t lineMode; // LineMode: 0 manual, 1 seguir, 2 buscar, 3 detenido
  RobotState state;
};

/** Crea la cola de telemetría y TaskBalanceo. Llamar al final de setup(). */
void startControlTask();

/**
 * @brief Detiene el control y los motores y espera a que la tarea confirme.
 *        Cada llamada debe liberarse con resumeControl(), también si devuelve false.
 * @return true si la tarea quedó en pausa antes de timeoutMs.
 */
bool pauseControl(uint32_t timeoutMs = 500);

/** Libera una pausa; con todas liberadas el control se reanuda (desactivado hasta que el robot esté vertical). */
void resumeControl();

/**
 * @brief Pausa el control, ejecuta `action` y lo reanuda.
 * @return false si la tarea no se detuvo (la acción no se ejecuta).
 */
bool runWithControlPaused(void (*action)());

/** Fallas que detienen el robot (quedan en parada de emergencia hasta "arm"). */
enum class ControlFault : uint8_t
{
  None,
  EncoderLeft,  // PWM aplicado y el encoder izquierdo no cuenta
  EncoderRight, // ídem, derecho
  EncoderBoth,
  EncoderLeftSign, // la rueda izquierda gira en contra del PWM: signo del encoder o del motor
  EncoderRightSign
};

/** Falla detectada desde la última llamada (None si no hubo). La consume: llamar desde loop(). */
ControlFault takeControlFault();

/** Activa (true) o libera (false) la parada de emergencia. */
void setEStop(bool on);

/** @return true si el control está activo (robot vertical y controlando). */
bool isControlActive();

/** @return true si la parada de emergencia está activa. */
bool isEStop();

/** Saca la trama más antigua de la cola, sin bloquear. @return false si está vacía. */
bool receiveTelemetry(Telemetry &out);

/** @return Tramas descartadas porque la cola estaba llena. */
uint32_t droppedTelemetry();

/** @return "IDLE", "ACTIVE" o "ESTOP". */
const char *robotStateName(RobotState s);
