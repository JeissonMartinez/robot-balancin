/**
 * @file state_feedback.h
 * @brief Estructura StateFeedback: realimentación de estados sobre los dos lazos de RPM.
 *
 * La rueda es una fuente de velocidad (cada una con su lazo de RPM). El equilibrio pide una
 * ACELERACIÓN de rueda y la integra en la RPM deseada (la misma ley de estructura_estados.h del
 * repositorio Identificacion_motor_DC, diseñada por ubicación de polos):
 *
 *   α = Kθ·θ + Kω·θ' + Kv·(v − v_ref) + Kx·(x − x_ref)          [RPM/s]
 *   v ← v + α·dt (±rpm_ref_max);  x_ref ← x_ref + v_ref·dt
 *   RPM_izq = v − d,  RPM_der = v + d      (d: diferencia para girar)
 *   PWM de cada rueda = su lazo de RPM (prealimentación por sentido + PI, rpm_loop.h)
 *
 *  - θ [°] positivo hacia ADELANTE y ya sin θ0: θ = cascade_sign·(ángulo − setpoint) − corrección.
 *  - x [vueltas]: promedio del giro de las dos ruedas desde que se armó.
 *  - Las cuatro ganancias son positivas. Kv y Kx van en el mismo sentido que la velocidad y la
 *    posición: para frenar o volver, el robot primero se inclina hacia atrás.
 *  - Giro: d = yaw_sign·[r_ref·(vía/2)/radio/6 + Kψ·(ψ_ref − ψ)], con ψ de la ODOMETRÍA (diferencia
 *    de giro entre ruedas). No usa el giroscopio: no puede realimentar con el signo cambiado.
 *    r_ref > 0 gira a la izquierda (la rueda derecha se adelanta); si gira al revés, yaw_sign = −1.
 *  - El error de posición se acota a ±SF_X_ERR_MAX: lo que sobra se descuenta de x_ref.
 *  - θ0 se corrige solo, despacio, con el robot quieto (sf_k_trim): el robot vuelve a su sitio
 *    aunque el punto de equilibrio no sea exactamente el setpoint.
 *  - Lazo de RPM: Kp = τ/(K·(λ + L)), Ki = Kp/τ con el modelo de cada rueda y sentido (config.h),
 *    L = periodo/2 + ventana/2. λ es sf_lambda.
 */
#pragma once
#include <Arduino.h>
#include "params.h"
#include "rpm_cascade.h" // CascadeState, CascadeOutput

/** Reinicia integradores, posición, rumbo, corrección de θ0 y los dos lazos de RPM. */
void stateFeedbackReset();

/**
 * @brief Un paso de la estructura StateFeedback.
 * @param angle Ángulo [°]; @param rate Velocidad angular de inclinación [°/s];
 * @param yawRate Velocidad de giro vertical del giroscopio [°/s] (sólo telemetría);
 * @param periodMs Periodo del control; @param dt Tiempo medido [s].
 */
CascadeOutput stateFeedbackStep(const Params &p, float angle, float rate, float yawRate, uint32_t periodMs, float dt);

/** Estado del último paso (mismos campos que RpmCascade; los términos del lazo de RPM, promediados). */
CascadeState stateFeedbackState();
