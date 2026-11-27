/**
 * @file config.h
 * @brief Configuración de pines y parámetros del robot balancín (ESP32-S3).
 *
 * Secciones:
 *  - BOTÓN:     BTN_CAL, botón de calibración de la MPU (activo en LOW).
 *  - I2C / MPU: pines SDA/SCL del MPU6050.
 *  - MOTORES:   pines del puente H TB6612FNG (dirección, PWM y STBY).
 *  - PWM:       frecuencia, resolución y canales/timers LEDC.
 *  - ENCODERS:  pines de cuadratura y relación de pulsos por vuelta de rueda.
 *  - CONTROL:   periodo del lazo, límites de seguridad y telemetría.
 *  - Parámetros de ajuste (estructura, ganancias, RN, zona muerta, seguridad, DLPF):
 *    los valores de este archivo son los de FÁBRICA. En ejecución se usan los de
 *    params.cpp, que se ajustan por el protocolo (docs/hmi/PROTOCOLO.md) y, si se
 *    guardaron con "save", se cargan de NVS al arrancar y mandan sobre estos.
 *    Para volver a estos valores: comando "defaults" y luego "save".
 *
 * Notas de hardware:
 *  - GPIO 3 (R_A) y GPIO 46 (R_B) son pines de arranque (strapping) del ESP32-S3.
 *    Con GPIO 0 en alto (arranque normal) no afectan, pero si el robot no entra en
 *    modo descarga o no arranca, desconectar el encoder derecho al programar.
 */
#pragma once
#include <Arduino.h>
#include <driver/ledc.h>

// ===================== VERSIONES ===============================
#define FW_VERSION "0.12.0"
const int PROTOCOL_VERSION = 1;              // docs/hmi/PROTOCOLO.md
const uint32_t SERIAL_BAUD = 921600;         // 50 Hz de telemetría JSON ≈ 9 kB/s

// ===================== WIFI (wifi_link.h) ======================
// Por defecto el robot crea su red "Balancin-XXXX" (clave "bal-xxxxxx", única por chip).
// Modo, red y claves se cambian desde la HMI o con el comando "wifi" y quedan en NVS.
const uint32_t WIFI_STA_TIMEOUT_MS = 15000;  // sin conectar a la red local → levanta su AP
const uint8_t WIFI_MAX_WS_CLIENTS = 3;       // clientes WebSocket simultáneos

// ===================== GEOMETRÍA DEL ROBOT =====================
// ESTOS SON LOS DATOS QUE SE ACTUALIZAN AL CAMBIAR EL ROBOT (rueda, batería arriba, etc.).
// El radio y la vía se usan para la posición en cm y para girar. Las masas, el centro de masa y la
// inercia NO entran al control: sirven para calcular a y b (robot_model.h), que la HMI usa para
// avisar si Kθ queda por debajo del mínimo. Las ganancias se recalculan aparte, con el notebook.
// Los valores de masa, centro de masa e inercia son los del prototipo de la guía de modelado:
// POR MEDIR en este robot.
const float ROBOT_WHEEL_RADIUS_M = 0.0325f;  // Radio de la rueda [m] (medido: rueda de 6.5 cm)
const float ROBOT_TRACK_WIDTH_M = 0.116f;    // Vía: distancia entre los centros de las ruedas [m]
const float ROBOT_WHEEL_MASS_KG = 0.030f;    // Masa de UNA rueda [kg]
const float ROBOT_BODY_MASS_KG = 0.600f;     // Masa del cuerpo, con placas y batería [kg]
const float ROBOT_COM_HEIGHT_M = 0.070f;     // Del eje de las ruedas al centro de masa del cuerpo [m]
const float ROBOT_BODY_INERTIA_KGM2 = 1.0e-3f; // Inercia del cuerpo respecto a su centro de masa [kg·m²]

// ===================== BATERÍA =================================
// El parámetro bat_cells (2 o 3, se cambia desde la HMI) dice con qué batería está el robot. Con
// eso se escala el modelo de los motores y el techo de la RPM deseada (robot_model.h).
const uint8_t BAT_CELLS_DEFAULT = 2;         // 2 = LiPo 2S, 3 = LiPo 3S
const float BAT_CELL_NOMINAL_V = 3.75f;      // Voltaje medio por celda en uso: 2S ≈ 7.5 V, 3S ≈ 11.25 V
const float MOTOR_ID_VOLTAGE = 7.51f;        // Voltaje de la batería en la identificación de WHEEL_L y WHEEL_R
// Techo de la RPM deseada: esta fracción de la velocidad libre con PWM 255. El resto es el margen
// que el lazo de RPM necesita para corregir. En 2S da ≈ 50 RPM y en 3S ≈ 77 RPM.
const float RPM_CEILING_FRACTION = 0.85f;

// ===================== BOTÓN ==================================
#define BTN_CAL 10
const uint32_t BTN_DEBOUNCE_MS = 50;

// ===================== I2C / MPU ==============================
#define I2C_SDA 41
#define I2C_SCL 42
// Filtro pasa-bajas digital interno del MPU6050 (registro CONFIG). Por defecto está en
// 256 Hz y el giroscopio capta la vibración de motores y el golpe del juego de la
// reductora, que la acción derivativa amplifica. 3 = 42 Hz (retardo ≈ 4.8 ms).
// Valores: 0=256, 1=188, 2=98, 3=42, 4=20, 5=10, 6=5 Hz.
const uint8_t MPU_DLPF_MODE = 3;

// ===================== PINES MOTORES ==========================
#define AIN1 7
#define AIN2 6
#define PWMA 5
#define BIN1 16
#define BIN2 17
#define PWMB 18
#define STBY 15

// ===================== PWM ====================================
#define PWM_FREQ 20000
#define PWM_RES 8
// Verificado en el banco (M0, P4): el canal A del TB6612FNG mueve la rueda DERECHA y el B la
// izquierda (antes se suponía al revés; no importaba porque el control da el mismo PWM a ambos).
const ledc_channel_t CH_A = LEDC_CHANNEL_0; // Motor derecho (A)
const ledc_channel_t CH_B = LEDC_CHANNEL_1; // Motor izquierdo (B)
const ledc_timer_t TIMER_A = LEDC_TIMER_0;
const ledc_timer_t TIMER_B = LEDC_TIMER_1;

// ===================== PINES ENCODERS ==========================
#define R_A 3
#define R_B 46
#define L_A 9
#define L_B 11
// Motorreductor 25GA370-12V-100RPM con encoder, alimentado con LiPo 2S (8.4 V):
// velocidad máxima esperada ≈ 100 · 8.4/12 ≈ 70 RPM en la rueda.
// Los encoders se leen con el contador de pulsos por hardware (PCNT) en cuadratura x4:
// cuenta los flancos de subida y de bajada de A y de B (ver encoders.h).
const int ENC_PPR_MOTOR = 11;                // Pulsos por canal por vuelta del eje del motor (nominal)
const int ENC_DECODE = 4;                    // Cuentas por pulso (x4)
const int CPR = ENC_PPR_MOTOR * ENC_DECODE;  // Cuentas por vuelta del eje del motor
// Medido (M0, P2): 52 361 cuentas en 20 vueltas de la rueda derecha = 2 618 por vuelta, la
// mitad de 44 · 119. Desde la rueda no se distingue si cambia la reducción o los pulsos del
// encoder; para el control sólo importa este número.
const float PPR_WHEEL = 2618.0f;             // Cuentas por vuelta de rueda (nominal, sólo informativo)
// Medidas por rueda con el motor izquierdo nuevo (Identificacion_motor_DC, 2026-11-11, comando "c").
// Son las que usa todo el firmware: RPM, posición y lazos.
const float CPR_WHEEL_L = 2499.0f;           // Rueda izquierda (encoder en GPIO 9/11)
const float CPR_WHEEL_R = 2489.3f;           // Rueda derecha (encoder en GPIO 3/46)
const float GEAR_RATIO = PPR_WHEEL / CPR;    // Reducción equivalente (≈ 59.5)
// Filtro de glitches del PCNT: ignora pulsos más cortos que esto (máx. ≈ 12.7 µs). A 70 RPM
// de rueda cada canal cambia cada ~650 µs y entre A y B pasan ~330 µs: 10 µs no pierde cuentas.
const uint32_t ENC_GLITCH_NS = 10000;
// Signo de cada encoder para que PWM > 0 (adelante) dé RPM > 0.
// La telemetría mostró RPM negativas con PWM positivo; verificar girando cada rueda a mano.
const int ENC_L_SIGN = +1;                   // motor nuevo en cuadratura (antes −1, sin efecto con un canal)
const int ENC_R_SIGN = -1;
// El motor izquierdo se reemplazó (2026-11): los dos encoders están en cuadratura.
const bool USE_LEFT_ENCODER = true;
// Encoder izquierdo de un solo canal (provisional, hasta reemplazar el motor): el PCNT cuenta
// los flancos de A (x2, cada flanco vale 2 cuentas para mantener PPR_WHEEL) y el sentido se
// toma del último PWM distinto de 0 aplicado a ese motor. Falla mientras la rueda gira contra
// el PWM (inversiones, frenado, rueda empujada): no sirve para equilibrar. false = cuadratura x4.
const bool ENC_L_SINGLE_CHANNEL = false;

// ===================== BANCO DE MOTORES (bench.h) ==============
// Pruebas de lazo abierto de cada motor con el robot sobre un soporte (ruedas en el aire).
const uint32_t BENCH_LIVE_MS = 20;           // Trama "mot" en vivo cada 20 ms (50 Hz)
const size_t BENCH_MAX_SAMPLES = 4000;       // Muestras por ensayo (20 B c/u = 80 kB de RAM)
const uint8_t BENCH_MAX_SEGMENTS = 16;       // Tramos [PWM o RPM, ms] por ensayo
const uint32_t BENCH_MAX_PERIOD_MS = 20;     // Período de muestreo de un ensayo: 1..20 ms
const uint32_t BENCH_MANUAL_TIMEOUT_MS = 30000; // El PWM manual se apaga si no se renueva
const int BENCH_GET_MAX_ROWS = 200;          // Filas por respuesta al leer un ensayo

// ===================== LAZO DE RPM (banco, M2) =================
// Lazo de la rueda DERECHA: u = u_ff + Kp·e + Ki·∫e, e = RPM_ref − RPM medida en una ventana.
// El izquierdo (encoder dañado) es seguidor: recibe el mismo PWM. Valores iniciales de M1
// (K = 0.25 RPM/PWM, τ = 20 ms, batería 7.65 V) por cancelación de polo con λ = 50 ms.
// Se cambian en ejecución con "bench" op "rpmcfg" (no se guardan en NVS).
const float RPM_KP_DEFAULT = 1.33f;          // [PWM/RPM]
const float RPM_KI_DEFAULT = 67.0f;          // [PWM/(RPM·s)] = Kp / τ
const uint8_t RPM_TS_MS_DEFAULT = 5;         // Período del lazo [ms]
const uint8_t RPM_WIN_MS_DEFAULT = 10;       // Ventana de medición de la RPM [ms] (1 cuenta = 2.3 RPM)
const float RPM_FF_K_DEFAULT = 0.26f;        // Prealimentación: RPM ≈ K·|u| − B → u_ff = (|r| + B)/K (rueda derecha, 2026-11)
const float RPM_FF_B_DEFAULT = 1.88f;        // [RPM]
// Modelo de referencia (M2, 0.7.1): el error se calcula contra la referencia filtrada con
// esta constante de tiempo (la del motor, M1), mientras la prealimentación usa la referencia
// sin filtrar. Si el motor se parece al modelo, el error en la subida es ~0 y el PI no agrega
// sobrepico (con 0.7.0 el escalón 10 → 30 RPM tenía ~17 % de sobrepico). 0 = sin modelo.
const uint8_t RPM_REF_TAU_MS_DEFAULT = 20;
// Tope del término integral [PWM]. La integración condicional ya evita el windup en saturación;
// 100 (0.7.0) no alcanzaba sin prealimentación (a 30 RPM hacen falta ~130 de PWM).
const float RPM_I_MAX_DEFAULT = 255.0f;
const float BENCH_MAX_RPM = 100.0f;          // Referencia máxima [RPM] (≈ 61 RPM con PWM 255 en 2S; ≈ 96 en 3S)

// ===================== CONTROL ================================
const uint32_t CONTROL_PERIOD_MS = 20;       // Periodo de TaskBalanceo (50 Hz) en SpeedOuter y AngleOuter
const uint32_t CASCADE_PERIOD_MS = 5;        // Periodo en RpmCascade y StateFeedback (200 Hz, M3): el margen se pierde con retardos
const uint32_t TELEMETRY_PERIOD_MS = 20;     // La telemetría sale a 50 Hz con cualquier periodo de control
// Filtro complementario: constante de tiempo de la corrección con el acelerómetro. 0.98 a 50 Hz
// equivale a τ = 0.98 s; se mantiene igual a cualquier periodo (α = τ/(τ + dt)).
const float ANGLE_FILTER_TAU_S = 0.98f;
// Pasa-bajas de las RPM de la telemetría: 0.7/0.3 a 50 Hz equivale a τ = 46.7 ms
const float WHEEL_RPM_FILTER_TAU_S = 0.0467f;
const float PWM_LIMIT = 255.0f;              // Saturación de PWM (8 bits)
const float MAX_ANGLE = 40.0f;               // |ángulo| > MAX_ANGLE => robot caído, motores off
const float REARM_ANGLE = 5.0f;              // |ángulo| < REARM_ANGLE => se reanuda el control
// Compensación de zona muerta de los motores. La prueba 'd' midió que la rueda arranca con
// PWM ≈ 22-26 (con el robot apoyado). Se compensa algo menos (arrancar desde parado cuesta
// más que mantener el giro; compensar de más produce oscilación). 0 = desactivada.
const float PWM_DEADBAND = 14.0f;
// Por debajo de |PWM| < PWM_DEADBAND_BLEND la compensación crece linealmente desde 0, para
// que el ruido del controlador en reposo no se convierta en golpes de ±PWM_DEADBAND.
const float PWM_DEADBAND_BLEND = 4.0f;
// La tarea de control publica una trama por ciclo (50 Hz). Por Serial se envía 1 de cada
// TELEMETRY_DIV_DEFAULT (5 = 10 Hz, legible en el monitor); el comando "tel" lo cambia.
const uint8_t TELEMETRY_DIV_DEFAULT = 5;

// ===================== RpmCascade (M3) =========================
// α = s·[Kθ·(θ − θ_setpoint) + Kω·ω] + Kv·RPM_ref   [RPM/s];   RPM_ref += α·dt (±RPM_REF_MAX)
// La RPM deseada pasa al lazo de RPM de M2 (rueda derecha; el izquierdo, seguidor).
// Ganancias iniciales por ubicación de polos con la geometría medida (centro de masa 4.5 cm sobre
// el eje, rueda de 6.5 cm, 675 g): péndulo (l + r)·θ'' = g·θ − a, polo inestable 11.3 rad/s;
// ω_n = 12 rad/s, ζ ≈ 1. Estables con hasta ~30 ms de retardo adicional (docs/control/M3).
// s = −1: un ángulo negativo (inclinado hacia adelante) pide aceleración hacia adelante.
// Kv > 0 en el MISMO sentido de la velocidad: para frenar, el robot primero acelera un poco más
// y así se inclina hacia atrás (término débil; el lazo de velocidad completo es M4).
const float CASCADE_SIGN = -1.0f;
// Valores de fábrica = sintonía en el robot. M3 (sesión 51): Kθ 90, Kω 8, Kv 2 (el cálculo daba
// 110, 9.5, 1.5). M4 (sesión 55): con el término de posición se bajó Kθ a 42.4 y se subió Kx: la
// posición sigue a la referencia (ver K_X).
const float K_THETA = 42.4f;                 // [RPM/s por °]
const float K_OMEGA = 8.0f;                  // [RPM/s por °/s]
const float K_VEL = 2.0f;                    // [1/s]
// Tope de la RPM deseada. A 7.5 V la rueda da ≈ 53 RPM con PWM 255: con 60 (sesión 55) el lazo de
// RPM se quedaba saturado y sin margen para equilibrar (sesión 64). 45 deja ≈ 15 % de margen.
const float RPM_REF_MAX = 45.0f;             // [RPM]
const float RPM_FF_BLEND = 1.0f;             // [RPM] la prealimentación crece desde 0 hasta esta |r|

// ===================== Posición, velocidad y rumbo (M4) ========
// α += Kv·(RPM_ref − v_ref) + Kx·(x − x_ref),  x_ref += v_ref·dt   (x en vueltas de la rueda derecha)
// Kx, como Kv, en el MISMO sentido de la posición: si el robot quedó adelante, se le pide
// aceleración hacia adelante; así se inclina hacia atrás y vuelve. El cálculo daba 40 sobre la
// sintonía de M3; en el robot (sesión 55) quedó 152.4 con Kθ 42.4. Ojo: si θ0 no coincide con el
// punto de equilibrio real, el robot se queda desplazado Kθ·Δθ/Kx (por eso conviene Kx alto).
const float K_X = 152.4f;                    // [RPM/s por vuelta]
const float V_REF_MAX = 20.0f;               // Velocidad máxima pedida desde la HMI [RPM] (≈ 7 cm/s)
const float V_ACCEL = 20.0f;                 // Rampa de la velocidad pedida [RPM/s]
// Rumbo (M4b): el izquierdo va en lazo abierto; el giroscopio z hace de «encoder» de la diferencia
// entre ruedas. Δ = s_ψ·[Kψ·(ψ_ref − ψ) + Kr·(r_ref − ω_z)] se suma al PWM del izquierdo.
// Planta aprox.: 1 PWM de diferencia ≈ 0.42 °/s de giro (0.25 RPM/PWM, rueda 6.5 cm, vía 11.6 cm).
const float K_PSI = 5.0f;                    // [PWM/°]
const float K_R = 2.0f;                      // [PWM/(°/s)]
const float YAW_SIGN = 1.0f;                 // ±1: verificar en la prueba del rumbo
const float R_REF_MAX = 30.0f;               // Giro máximo pedido [°/s]
const float YAW_DELTA_MAX = 80.0f;           // Tope de la corrección del izquierdo [PWM]
const uint32_t DRIVE_TIMEOUT_MS = 1000;      // Sin renovar el comando drive, v y r vuelven a 0
const float HOME_GAIN = 0.5f;                // «Volver al inicio»: v = −HOME_GAIN·x_ref·60 [1/s], tope v_ref_max/2
const float WHEEL_RADIUS_M = ROBOT_WHEEL_RADIUS_M; // Alias: se configura en GEOMETRÍA DEL ROBOT
const float YAW_BIAS_TAU_S = 3.0f;           // Aprendizaje de la deriva de ω_z con el robot quieto

// ===================== MODELO DE LOS MOTORES (2026-11) =========
// Identificación con el motor izquierdo nuevo (repositorio Identificacion_motor_DC,
// resultados/parametros_motor_Profesor_v3.json, batería 7.51 V). Recta por sentido:
// RPM ≈ K·PWM − N0. Allá las ruedas están rotuladas al revés (su «L» es el motor del canal A,
// PWM en GPIO 5, encoder 3/46, que aquí es la DERECHA): los valores se asignaron por pines.
struct WheelModel
{
  float kFwd, n0Fwd;   // adelante: [RPM/PWM], [RPM]
  float kBack, n0Back; // atrás
  float tauS;          // constante de tiempo [s]
  float cpr;           // cuentas por vuelta de rueda
};
const WheelModel WHEEL_L = {0.24194f, 2.06852f, 0.26134f, 2.51947f, 0.02038f, CPR_WHEEL_L};
const WheelModel WHEEL_R = {0.25822f, 1.88120f, 0.26156f, 1.88786f, 0.01993f, CPR_WHEEL_R};

// ===================== StateFeedback (realimentación de estados) =
// La misma ley de RpmCascade, α = Kθ·θ + Kω·θ' + Kv·(v − v_ref) + Kx·(x − x_ref), con lo que el
// robot ya permite al tener los dos encoders (state_feedback.h):
//  - cada rueda con su lazo de RPM y su modelo por sentido (PI por cancelación de polo, λ);
//  - x = promedio de las dos ruedas; el giro es una diferencia de RPM entre ruedas y el rumbo se
//    sostiene con la odometría (no depende del signo del giroscopio);
//  - el error de posición está acotado y θ0 se corrige solo con el robot quieto.
// Ganancias por ubicación de polos en −6, −6.5, −1.5 y −2 rad/s (taller2_diseno.ipynb, a = 54.3 1/s²,
// b = 0.293), probadas en el robot el 2026-11-20: θ con 0.5° de desviación estándar.
const float SF_K_THETA = 80.84f;             // [RPM/s por °]
const float SF_K_OMEGA = 10.92f;             // [RPM/s por °/s]
const float SF_K_V = 3.21f;                  // [1/s]
const float SF_K_X = 129.38f;                // [RPM/s por vuelta]
const float SF_LAMBDA_MS = 50.0f;            // λ del lazo de RPM: constante de tiempo en lazo cerrado
// Rumbo por odometría: RPM de diferencia por grado de error de rumbo. 1 RPM de diferencia por rueda
// son 3.4 °/s de giro: con 0.6 el rumbo se corrige con una constante de tiempo de ≈ 0.5 s.
const float SF_K_PSI = 0.6f;                 // [RPM/°]
// Corrección automática de θ0 con el robot quieto: θ0 se mueve en contra del error de posición.
// 1° de error en θ0 deja al robot a Kθ/Kx = 0.62 vueltas (12.7 cm) de su sitio; con 0.5 lo
// recupera con una constante de tiempo de ≈ 3 s, cinco veces más lenta que los polos de posición.
const float SF_K_TRIM = 0.5f;                // [°/s por vuelta] (0 = apagada)
const float SF_TRIM_MAX = 4.0f;              // Tope de la corrección de θ0 [°]
// El error de posición que entra a la ley se acota: si al robot lo empujan o se queda atrás, no
// pide una aceleración enorme para volver (sesión 64: 2 vueltas de error = 275 RPM/s y RPM al tope).
// Lo que pase de este valor se descuenta de la referencia: el robot «cede» ese terreno.
const float SF_X_ERR_MAX = 1.0f;             // [vueltas] (≈ 20 cm)
const float SF_TURN_MAX_RPM = 12.0f;         // Tope de la diferencia de RPM por rueda al girar
const float SF_ANGLE_FILTER_TAU_S = 0.5f;    // Filtro complementario con esta estructura (el del diseño)
const float TRACK_WIDTH_M = ROBOT_TRACK_WIDTH_M; // Alias: se configura en GEOMETRÍA DEL ROBOT

// ===================== SEGUIDOR DE LÍNEA (line_follow.h, M6) ===
// Sensor de 8 lecturas digitales. El orden del arreglo es de izquierda a derecha del robot; si
// queda al revés, el parámetro lf_mirror lo invierte sin recompilar.
// Ojo con estos pines (PCB fija): GPIO 0 y 45 son de arranque (si GPIO 0 está en bajo al
// encender, el ESP32 entra en modo de carga); GPIO 35-37 son de la PSRAM del módulo N16R8 (no
// habilitarla en platformio.ini); GPIO 48 lleva el LED RGB de la placa.
#define NUM_SENSORS 8
const uint8_t LINE_PINS[NUM_SENSORS] = {48, 45, 0, 35, 36, 37, 38, 40};
const float LINE_PITCH_MM = 9.525f;          // Distancia entre sensores (QTR-8); medir en el sensor montado
const uint8_t LINE_CROSS_COUNT = 5;          // Con tantos sensores en negro es un cruce: seguir derecho
const uint32_t LINE_LOST_STOP_MS = 1500;     // Sin línea este tiempo → se detiene
const float LINE_DERIV_TAU_S = 0.03f;        // Filtro de la derivada de la posición de la línea
// Valores de fábrica de la ley de giro (docs/control/M6_CONDUCCION.md): r = −(Kp·e + Kd·e')
const float LF_V = 30.0f;                    // Velocidad de crucero [RPM]
const float LF_KP = 1.0f;                    // [°/s por mm]
const float LF_KD = 0.1f;                    // [°/s por mm/s]
const float LF_K_CURVE = 0.0f;               // Cuánto baja la velocidad con el desvío (0 = constante)
const bool LF_BLACK_HIGH = true;             // true: el sensor entrega 1 sobre negro
const bool LF_MIRROR = false;                // true: invierte el orden de los sensores

// ===================== VIGILANCIA DE ENCODERS ===================
// Con PWM aplicado y sin pulsos, el lazo de RPM queda ciego: el robot se sostiene mal y, al
// volver los pulsos, se embala (sesión 64: los dos encoders en 0 durante 9 min). Sólo en las
// estructuras con lazo de RPM. Al detectar una falla el robot queda en parada de emergencia y
// avisa por la consola. Tres comprobaciones por rueda:
//  1. Ventana larga: en ENC_WATCH_WINDOW_MS el |PWM| medio fue ≥ ENC_WATCH_MEAN_PWM y el encoder
//     recorrió menos de ENC_WATCH_COUNTS. Es la que detecta la falla con el robot equilibrando
//     quieto (PWM bajo que cambia de signo). La zona muerta es de 10 a 20 de PWM: con 30 de media
//     una rueda sana siempre se mueve.
//  2. Racha: |PWM| ≥ ENC_WATCH_PWM en un sentido durante ENC_WATCH_MS sin cuentas (reacción
//     rápida; a PWM 90 una rueda libre da ≈ 350 cuentas en 400 ms).
//  3. Sentido: durante una racha la rueda avanza más de ENC_WATCH_REVERSE_COUNTS (0.12 vueltas)
//     en contra del PWM: el signo del encoder o del motor está al revés.
const uint32_t ENC_WATCH_WINDOW_MS = 1500;
const float ENC_WATCH_MEAN_PWM = 30.0f;
const float ENC_WATCH_PWM = 90.0f;
const uint32_t ENC_WATCH_MS = 400;
const int32_t ENC_WATCH_COUNTS = 8;
const int32_t ENC_WATCH_REVERSE_COUNTS = 300;

// ===================== PRUEBA DE ZONA MUERTA ('d' por Serial) ==
const int DEADBAND_TEST_MAX_PWM = 120;       // PWM máximo de la rampa
const uint32_t DEADBAND_TEST_STEP_MS = 80;   // Tiempo en cada escalón de PWM
// El encoder está en el eje del motor (antes de la reductora): al arrancar, el motor
// recorre primero el juego de los engranajes y genera pulsos sin que la rueda gire. Por eso
// se exige giro sostenido y en el sentido pedido durante varios escalones seguidos.
const long DEADBAND_TEST_PULSES = 8;         // Pulsos mínimos por escalón (en el sentido pedido)
const int DEADBAND_TEST_CONFIRM_STEPS = 3;   // Escalones seguidos con giro para darlo por válido
const uint32_t DEADBAND_TEST_SETTLE_MS = 1500; // Reposo antes de cada rampa

// ===================== ESTRUCTURA DE CONTROL =====================
// AngleOuter: estructura original. PID de ángulo (externo) -> referencia de velocidad
//             -> PI de velocidad (interno) -> PWM.
// SpeedOuter: estructura estándar de balancín. PI de velocidad (externo, lento) -> ángulo
//             deseado -> PD de ángulo (interno, 50 Hz) -> PWM. Corrige la deriva de posición.
// Se puede cambiar en ejecución (parámetro "structure"); los parámetros de ambas se conservan
// y el controlador se reinicia al cambiar.
enum class ControlStructure
{
  AngleOuter,
  SpeedOuter,
  RpmCascade, // M3: ángulo → aceleración de rueda → ∫ → RPM deseada → lazo de RPM (M2) → PWM
  StateFeedback // Realimentación de estados sobre los dos lazos de RPM (state_feedback.h)
};
// Desde fw 0.10.0 el robot arranca con StateFeedback. Ojo: si hay parámetros guardados en NVS,
// mandan ellos (también la estructura), salvo al migrar de un firmware anterior (params.cpp).
const ControlStructure CONTROL_STRUCTURE = ControlStructure::StateFeedback;

// --- Sólo SpeedOuter ---
// PWM = ANGLE_LOOP_PWM_GAIN · (Kp_angle·e + Kd_angle·de/dt). Igual a Kp_speed de la estructura
// original, para que KP_MIN/KP_MAX y Kd_angle den la misma ganancia efectiva en ambas.
const float ANGLE_LOOP_PWM_GAIN = 0.8f;
const uint32_t SPEED_LOOP_PERIOD_MS = 100;   // Periodo del lazo externo (10 Hz)
const float SPEED_REF_RPM = 0.0f;            // Velocidad deseada (0 = quedarse en su sitio)
const float MAX_TILT_REF_DEG = 4.0f;         // Límite del ángulo deseado que pide el lazo externo
// Signo del lazo externo: angle_ref = setpoint + SPEED_LOOP_SIGN · (Kp_v·v + Ki_v·∫v).
// Con estos motorreductores (casi fuentes de velocidad) y un lazo interno PD, un ángulo
// deseado > 0 se traduce en régimen permanente en avance (v ≈ 15 RPM por grado), así que el
// signo +1 hacía realimentación positiva: el robot se alejaba cada vez más rápido. -1 = negativa.
// Si con -1 el robot se aleja cada vez más rápido y Ref se queda en ±MAX_TILT_REF_DEG, volver a +1.
const float SPEED_LOOP_SIGN = -1.0f;

// ===================== GANANCIAS (valores de fábrica) ============
// Punto de equilibrio con la calibración actual del MPU (sesión 51: el robot se sostiene en
// ≈ −2°). Si se recalibra el MPU con el robot en su punto de equilibrio, volver a 0.
const float SETPOINT_ANGLE = -2.0f;          // Referencia del lazo de ángulo [°]
const float KD_ANGLE = 1.25f;                // ≈ Kd = 1 de la sintonía manual (PWM ≈ 0.8·salida)
const float KI_ANGLE = 1.0f;                 // Sólo AngleOuter
const float KP_SPEED = 0.8f;                 // Sólo AngleOuter (lazo interno de velocidad)
const float KI_SPEED = 0.0f;                 // Integral de velocidad desactivado hasta verificar encoders
// Lazo externo de velocidad (SpeedOuter). Ganancia de lazo ≈ 15 RPM/° · Kp_v; con 0.10 era
// 1.5 (> 1). Ki_v corrige que el cero calibrado no sea el punto de equilibrio real.
const float KP_V = 0.05f;                    // [°/RPM]
const float KI_V = 0.03f;                    // [°/(RPM·s)]

// ===================== RED NEURONAL (Kp adaptativa) ============
// Kp_angle = KP_MIN + (KP_MAX - KP_MIN) * salida_RN, con salida_RN en [0, 1].
// Ganancia efectiva ángulo→PWM ≈ Kp_speed · Kp_angle = 0.8 · Kp_angle. El rango 55..85
// equivale a 44..68 PWM/°, dentro de lo que la sintonía manual del informe halló estable
// (Kp 50-70; con 80 ya oscilaba).
const float KP_MIN = 70.0f; //55.0 // 70.0
const float KP_MAX = 70.0f; // 85.0  //70.0
// La RN sube Kp si |error de ángulo| > NN_ERROR_BAND y la baja si es menor [°].
// Más ancha que el ruido del ángulo para que Kp no suba con cada pequeña oscilación.
const float NN_ERROR_BAND = 1.0f;
// Tasa de aprendizaje del entrenamiento en línea. Con 2.25 los pesos crecían hasta que la
// RN conmutaba Kp entre KP_MIN y KP_MAX en un solo ciclo (efecto relé -> vibración).
const float NN_LEARNING_RATE = 0.5f;
// Constante de tiempo del filtro pasa-bajas aplicado a la Kp que propone la RN [s].
// Kp no puede cambiar más rápido que esto, aunque la salida de la RN salte.
const float KP_FILTER_TAU = 0.3f;
// true: la acción derivativa usa la velocidad angular del giroscopio (-ω) en vez de
// diferenciar el error; menos ruido y sin el retardo de un periodo.
const bool USE_GYRO_DERIVATIVE = true;
