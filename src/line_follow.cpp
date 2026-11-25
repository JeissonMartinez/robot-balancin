#include "line_follow.h"
#include "config.h"
#include "drive.h"
#include <atomic>

namespace
{
std::atomic<bool> autoRequested(false);
std::atomic<bool> keepOnExit(false);
std::atomic<uint32_t> published(0); // estado del último paso, empaquetado para loop()

LineMode mode = LineMode::Manual;
float e = 0, lastE = 0, deF = 0;
bool haveE = false;
uint32_t lostMs = 0;
uint8_t bits = 0;
bool seen = false;

const float E_MAX_MM = 3.5f * LINE_PITCH_MM;

// e en décimas de mm (16 bits con signo) | bits (8) | seen (1) | modo (2)
uint32_t pack(float eMm, uint8_t b, bool s, LineMode m)
{
  const int16_t e10 = (int16_t)lroundf(constrain(eMm, -100.0f, 100.0f) * 10.0f);
  return ((uint32_t)(uint16_t)e10) | ((uint32_t)b << 16) | ((uint32_t)s << 24) | ((uint32_t)m << 25);
}
} // namespace

void lineSetup()
{
  for (uint8_t i = 0; i < NUM_SENSORS; i++)
  {
    // GPIO 0 y 45 (arranque) y 48 (LED de la placa) quedan sin resistencia interna, como en la
    // prueba del sensor; el resto, con pull-down para que un pin suelto lea 0.
    const uint8_t pin = LINE_PINS[i];
    pinMode(pin, (pin == 0 || pin == 45 || pin == 48) ? INPUT : INPUT_PULLDOWN);
  }
}

bool lineAuto(bool on, String &err, bool keepCommand)
{
  if (on)
  {
    if (!lineState().seen)
    {
      err = "el sensor no ve la línea: poner el robot sobre la línea";
      return false;
    }
    keepOnExit.store(false);
    autoRequested.store(true);
    return true;
  }
  keepOnExit.store(keepCommand);
  autoRequested.store(false);
  return true;
}

bool lineAutoRequested()
{
  return autoRequested.load();
}

LineState lineStep(const Params &p, bool canDrive, float dt)
{
  // --- Lectura: bit i = sensor i en negro, con i = 0 a la izquierda del robot ---
  bits = 0;
  uint8_t count = 0;
  float sum = 0;
  for (uint8_t i = 0; i < NUM_SENSORS; i++)
  {
    const bool black = (digitalRead(LINE_PINS[i]) == HIGH) == p.lfBlackHigh;
    if (!black)
      continue;
    const uint8_t k = p.lfMirror ? NUM_SENSORS - 1 - i : i;
    bits |= 1 << k;
    count++;
    sum += (k - 0.5f * (NUM_SENSORS - 1)) * LINE_PITCH_MM;
  }
  seen = count > 0;
  if (seen)
  {
    const float now = count >= LINE_CROSS_COUNT ? 0.0f : sum / count; // cruce: seguir derecho
    // Derivada filtrada: con lecturas de 0 y 1 la posición cambia a saltos de medio sensor
    const float de = haveE && dt > 0 ? (now - e) / dt : 0.0f;
    deF += (de - deF) * dt / (LINE_DERIV_TAU_S + dt);
    e = lastE = now;
    haveE = true;
  }
  else
  {
    deF = 0;
    haveE = false; // al reaparecer, el salto no cuenta como derivada
  }

  // --- Modo ---
  if (autoRequested.load() && !canDrive)
    autoRequested.store(false); // el robot cayó o está en parada: hay que volver a encenderlo
  if (!autoRequested.load())
  {
    if (mode != LineMode::Manual && !keepOnExit.load())
      driveCommand(0, 0);
    mode = LineMode::Manual;
    lostMs = 0;
  }
  else if (seen)
  {
    mode = LineMode::Follow;
    lostMs = 0;
    const float r = -(p.lfKp * e + p.lfKd * deF);
    const float v = p.lfV * (1.0f - p.lfKCurve * fminf(1.0f, fabsf(e) / E_MAX_MM));
    driveCommand(v, constrain(r, -p.rRefMax, p.rRefMax));
  }
  else if (mode == LineMode::Stopped || lostMs >= LINE_LOST_STOP_MS)
  {
    mode = LineMode::Stopped;
    driveCommand(0, 0);
  }
  else
  {
    mode = LineMode::Search;
    lostMs += (uint32_t)lroundf(dt * 1000.0f);
    driveCommand(0.5f * p.lfV, lastE > 0 ? -p.rRefMax : p.rRefMax);
  }

  published.store(pack(lastE, bits, seen, mode));
  return {lastE, bits, seen, mode};
}

LineState lineState()
{
  const uint32_t v = published.load();
  return {(int16_t)(v & 0xFFFF) / 10.0f, (uint8_t)((v >> 16) & 0xFF), ((v >> 24) & 1) != 0, (LineMode)((v >> 25) & 3)};
}

const char *lineModeName(LineMode m)
{
  switch (m)
  {
  case LineMode::Follow:
    return "follow";
  case LineMode::Search:
    return "search";
  case LineMode::Stopped:
    return "stopped";
  default:
    return "manual";
  }
}
