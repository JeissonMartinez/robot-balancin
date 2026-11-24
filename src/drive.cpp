#include "drive.h"
#include "config.h"

namespace
{
portMUX_TYPE driveMux = portMUX_INITIALIZER_UNLOCKED;
float vCmd = 0, rCmd = 0;
uint32_t cmdMs = 0;
bool homing = false;
} // namespace

void driveCommand(float vRpm, float rDps)
{
  portENTER_CRITICAL(&driveMux);
  vCmd = vRpm;
  rCmd = rDps;
  homing = false;
  cmdMs = millis();
  portEXIT_CRITICAL(&driveMux);
}

void driveHome()
{
  portENTER_CRITICAL(&driveMux);
  vCmd = rCmd = 0;
  homing = true;
  portEXIT_CRITICAL(&driveMux);
}

void driveStatus(float &v, float &r, bool &home)
{
  portENTER_CRITICAL(&driveMux);
  v = vCmd;
  r = rCmd;
  home = homing;
  portEXIT_CRITICAL(&driveMux);
}

void driveReset()
{
  portENTER_CRITICAL(&driveMux);
  vCmd = rCmd = 0;
  homing = false;
  portEXIT_CRITICAL(&driveMux);
}

void driveTargets(float xRef, float vRef, float vMax, float &v, float &r)
{
  bool home;
  portENTER_CRITICAL(&driveMux);
  if (!homing && (vCmd != 0 || rCmd != 0) && millis() - cmdMs > DRIVE_TIMEOUT_MS)
    vCmd = rCmd = 0; // el enlace se cortó o se soltó el botón: detenerse donde está
  if (homing && fabsf(xRef) < 0.005f && fabsf(vRef) < 0.5f)
    homing = false;
  v = vCmd;
  r = rCmd;
  home = homing;
  portEXIT_CRITICAL(&driveMux);
  if (home)
    v = constrain(-HOME_GAIN * xRef * 60.0f, -vMax / 2, vMax / 2);
  v = constrain(v, -vMax, vMax);
}
