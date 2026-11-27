/**
 * @file robot_model.h
 * @brief Lo que depende de la batería y de la geometría del robot (config.h).
 *
 * Batería (parámetro bat_cells): el motor se identificó a MOTOR_ID_VOLTAGE. La pendiente K de la
 * recta RPM = K·PWM − N0 es proporcional al voltaje, así que con otra batería se escala:
 *   K_efectiva = K · (celdas · BAT_CELL_NOMINAL_V) / MOTOR_ID_VOLTAGE
 * N0 (en RPM) no se escala: es el efecto de la fricción, que no depende del voltaje.
 * De ahí salen la prealimentación, el Kp y el Ki de cada lazo de RPM, y el techo de la RPM
 * deseada: RPM_CEILING_FRACTION de la velocidad libre con PWM 255.
 *
 * Geometría: constantes a y b de la planta que ve la ley de estados, θ'' = a·θ − b·α
 * (docs/control/M5_ESTADOS.md, sección 5). El firmware no las usa para controlar: van en el
 * mensaje "hello" para que la HMI avise si Kθ queda por debajo del mínimo (a + kx)/b.
 */
#pragma once
#include <Arduino.h>
#include "config.h"
#include "params.h"

/** Factor de K por la batería en uso (1.0 con la batería de la identificación). */
static inline float batteryScale(const Params &p)
{
  return p.batCells * BAT_CELL_NOMINAL_V / MOTOR_ID_VOLTAGE;
}

/** Techo de la RPM deseada con la batería en uso: deja margen bajo la velocidad libre del motor más lento. */
static inline float rpmCeiling(const Params &p)
{
  const float s = batteryScale(p);
  const float freeL = fminf(WHEEL_L.kFwd, WHEEL_L.kBack) * s * 255.0f - fmaxf(WHEEL_L.n0Fwd, WHEEL_L.n0Back);
  const float freeR = fminf(WHEEL_R.kFwd, WHEEL_R.kBack) * s * 255.0f - fmaxf(WHEEL_R.n0Fwd, WHEEL_R.n0Back);
  return RPM_CEILING_FRACTION * fminf(freeL, freeR);
}

/** Tope vigente de la RPM deseada: el parámetro rpm_ref_max, sin pasar del techo de la batería. */
static inline float rpmLimit(const Params &p)
{
  return fminf(p.rpmRefMax, rpmCeiling(p));
}

/** Planta linealizada con la rueda como fuente de velocidad. */
struct RobotModel
{
  float a;       // [1/s²]
  float b;       // adimensional
  float thetaEqPerDeg; // grados de inclinación de equilibrio por grado de rampa (ángulos pequeños)
};

static inline RobotModel robotModel()
{
  const float r = ROBOT_WHEEL_RADIUS_M;
  const float iw = 0.5f * ROBOT_WHEEL_MASS_KG * r * r; // disco macizo
  const float A = 2.0f * ROBOT_WHEEL_MASS_KG + 2.0f * iw / (r * r) + ROBOT_BODY_MASS_KG;
  const float B = ROBOT_BODY_MASS_KG * ROBOT_COM_HEIGHT_M;
  const float C = ROBOT_BODY_INERTIA_KGM2 + ROBOT_BODY_MASS_KG * ROBOT_COM_HEIGHT_M * ROBOT_COM_HEIGHT_M;
  const float j0 = C + 2.0f * r * B + r * r * A;
  return {B * 9.81f / j0, r * (B + r * A) / j0, r * (ROBOT_BODY_MASS_KG + 2.0f * ROBOT_WHEEL_MASS_KG) / B};
}
