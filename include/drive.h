/**
 * @file drive.h
 * @brief Mando de conducción compartido por RpmCascade y StateFeedback (comando "drive").
 *
 * loop() escribe la velocidad [RPM] y el giro [°/s] pedidos; TaskBalanceo los lee en cada ciclo.
 * El mando se vence a los DRIVE_TIMEOUT_MS sin renovar (enlace cortado o botón suelto).
 * «Volver al inicio» lleva x_ref a 0 con velocidad limitada.
 */
#pragma once
#include <Arduino.h>

/** Velocidad [RPM] y giro [°/s] pedidos; cancela «volver al inicio». Llamar desde loop(). */
void driveCommand(float vRpm, float rDps);

/** «Volver al inicio»: lleva x_ref a 0 con velocidad limitada. */
void driveHome();

/** Estado de la conducción para el ack: v y r pedidos, si va al inicio. */
void driveStatus(float &v, float &r, bool &home);

/** Borra el mando (al re-armar el control). */
void driveReset();

/**
 * @brief Mando vigente para este ciclo de control, ya con vencimiento y «volver al inicio».
 * @param xRef Referencia de posición [vueltas]; @param vRef velocidad pedida con rampa [RPM];
 * @param vMax tope de la velocidad [RPM]. @param v, r Salidas sin rampa (v ya acotada a ±vMax).
 */
void driveTargets(float xRef, float vRef, float vMax, float &v, float &r);
