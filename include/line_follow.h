/**
 * @file line_follow.h
 * @brief Conducción automática (M6): sigue la línea negra con el sensor de 8 lecturas digitales.
 *
 * No toca el equilibrio: sólo decide la velocidad y el giro y los entrega con driveCommand(),
 * igual que los botones de la HMI. Funciona con las estructuras que conducen (StateFeedback y
 * RpmCascade).
 *
 *   e [mm] = Σ posición_i·lectura_i / Σ lectura_i      posición_i = (i − 3.5)·LINE_PITCH_MM
 *   r_ref = −(Kp·e + Kd·e')   [°/s]                    e > 0: la línea está a la DERECHA
 *   v = lf_v·(1 − lf_k_curve·|e|/e_máx)                (lf_k_curve = 0: velocidad constante)
 *
 * - r_ref > 0 gira a la izquierda (convenio de drive.h): con la línea a la derecha, r_ref < 0.
 * - Con LINE_CROSS_COUNT o más sensores en negro (un cruce), sigue derecho: e = 0.
 * - Sin línea: gira al máximo hacia el lado donde se vio por última vez, a media velocidad
 *   («buscar»). A los LINE_LOST_STOP_MS sin verla, se detiene en su sitio hasta apagar el modo.
 * - El modo se apaga solo si el robot deja de controlar (caída o parada) y con cualquier mando
 *   manual de conducción.
 * - driveCommand() se vence a 1 s: si este módulo dejara de ejecutarse, el robot se detiene.
 * - Los sensores se leen siempre, también en manual, para verlos en la HMI.
 */
#pragma once
#include <Arduino.h>
#include "params.h"

enum class LineMode : uint8_t
{
  Manual,  // conducción con los botones
  Follow,  // siguiendo la línea
  Search,  // sin línea: girando hacia donde se vio
  Stopped  // sin línea demasiado tiempo: detenido
};

struct LineState
{
  float e;       // posición de la línea [mm], + derecha (la última conocida si no se ve)
  uint8_t bits;  // bit i = sensor i ve negro (i = 0: izquierda)
  bool seen;     // algún sensor ve la línea
  LineMode mode;
};

/** Configura los pines del sensor. Llamar una vez en setup(). */
void lineSetup();

/**
 * @brief Enciende o apaga la conducción automática. Llamar desde loop().
 * @param keepCommand Al apagar: true conserva el mando de conducción vigente (lo va a poner
 *        quien llama); false detiene el robot.
 * @return false (con `err`) si se pide encender y el sensor no ve la línea.
 */
bool lineAuto(bool on, String &err, bool keepCommand = false);

/** @return true si la conducción automática está pedida. */
bool lineAutoRequested();

/**
 * @brief Lee el sensor y, en automático, entrega velocidad y giro. Llamar desde TaskBalanceo
 *        en cada ciclo, antes del paso del control.
 * @param canDrive El robot está controlando con una estructura que conduce.
 */
LineState lineStep(const Params &p, bool canDrive, float dt);

/** Estado del último paso (para el ack del comando "auto"). */
LineState lineState();

/** @return "manual", "follow", "search" o "stopped". */
const char *lineModeName(LineMode m);
