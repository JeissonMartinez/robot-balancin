#include <Arduino.h>

#include "config.h"
#include "encoders.h"
#include "motors.h"
#include "mpu_block.h"
#include "nn_cascade_block.h"
#include "params.h"
#include "protocol.h"
#include "tasks_block.h"
#include "console.h"
#include "wifi_link.h"
#include "mqtt_link.h"
#include "bench.h"
#include "line_follow.h"
#include "robot_model.h"

// Devuelve true una vez por pulsación: LOW estable BTN_DEBOUNCE_MS y luego soltado.
static bool calibrationButtonPressed()
{
  if (digitalRead(BTN_CAL) != LOW)
    return false;
  delay(BTN_DEBOUNCE_MS);
  if (digitalRead(BTN_CAL) != LOW)
    return false;
  while (digitalRead(BTN_CAL) == LOW)
    delay(10);
  return true;
}

// Canal Serial: telemetría en texto a 10 Hz por defecto, legible en el monitor
static Channel serialChannel = {Serial, {true, false, TELEMETRY_DIV_DEFAULT}};

static void printHelp()
{
  Console.println();
  Console.println("Comandos (escribir la letra en el monitor serie):");
  Console.println("  d  prueba de zona muerta de motores");
  Console.println("  c  calibrar MPU (igual que el botón)");
  Console.println("  t  pausar / reanudar la telemetría");
  Console.println("  j  telemetría en JSON a 50 Hz / en texto a 10 Hz");
  Console.println("  e  parada de emergencia (motores off, no se re-arma)");
  Console.println("  a  liberar la parada de emergencia");
  Console.println("  p  mostrar los parámetros activos (JSON)");
  Console.println("  w  estado del WiFi (red, clave, dirección)");
  Console.println("  b  entrar / salir del banco de motores (robot sobre un soporte)");
  Console.println("  ?  esta ayuda");
  Console.println("Las líneas que empiezan con '{' son comandos JSON (docs/hmi/PROTOCOLO.md).");
}

static void reportPaused(bool ok)
{
  if (ok)
    Console.println(">> Control reanudado (se activa al poner el robot vertical).");
  else if (benchActive())
    Console.println(">> El banco de motores está activo: salir con 'b' antes de esta acción.");
  else
    Console.println(">> ERROR: la tarea de control no se detuvo. Acción cancelada.");
}

static void handleKey(char cmd)
{
  switch (cmd)
  {
  case 'd':
  case 'D':
    reportPaused(runDeadband());
    break;
  case 'c':
  case 'C':
    reportPaused(runCalibration());
    break;
  case 't':
  case 'T':
    serialChannel.tel.enabled = !serialChannel.tel.enabled;
    Console.println(serialChannel.tel.enabled ? ">> Telemetría reanudada." : ">> Telemetría en pausa.");
    break;
  case 'j':
  case 'J':
  {
    TelemetryOutput &o = serialChannel.tel;
    o.json = !o.json;
    o.div = o.json ? 1 : TELEMETRY_DIV_DEFAULT;
    Console.println(o.json ? ">> Telemetría JSON a 50 Hz." : ">> Telemetría en texto a 10 Hz.");
    break;
  }
  case 'e':
  case 'E':
    setEStop(true);
    Console.println(">> PARADA DE EMERGENCIA. Enviar 'a' para liberar.");
    break;
  case 'a':
  case 'A':
    setEStop(false);
    Console.println(">> Parada liberada. El control se activa al poner el robot vertical.");
    break;
  case 'p':
  case 'P':
    protocolWriteParams(Serial);
    break;
  case 'w':
  case 'W':
    wifiPrintInfo(Console);
    break;
  case 'b':
  case 'B':
    if (benchActive())
      benchExit();
    else
    {
      String err;
      if (!benchEnter(err))
        Console.printf(">> ERROR: %s\n", err.c_str());
    }
    break;
  case '?':
  case 'h':
  case 'H':
    printHelp();
    break;
  default:
    break; // Ignora saltos de línea y otras teclas
  }
}

// Separa la entrada del Serial: una línea que empieza con '{' es un comando JSON (hasta
// '\n'); cualquier otro carácter suelto es una tecla.
static void pollSerial()
{
  static char line[1024];
  static size_t len = 0;
  static bool inJson = false;
  static bool overflow = false;

  while (Serial.available())
  {
    char c = Serial.read();
    if (!inJson)
    {
      if (c == '{')
      {
        inJson = true;
        overflow = false;
        line[0] = c;
        len = 1;
      }
      else
        handleKey(c);
      continue;
    }

    if (c == '\n' || c == '\r')
    {
      inJson = false;
      if (overflow)
      {
        Serial.println("{\"type\":\"ack\",\"id\":null,\"ok\":false,\"err\":\"línea demasiado larga\"}");
        continue;
      }
      line[len] = '\0';
      protocolHandleLine(line, serialChannel);
    }
    else if (len < sizeof(line) - 1)
      line[len++] = c;
    else
      overflow = true;
  }
}

// Cada trama va a cada canal según su propia configuración (tel). Por WiFi, si algún
// cliente tiene la cola llena, la trama se descarta en vez de acumular retraso.
static void pumpTelemetry()
{
  Telemetry t;
  const TelemetryOutput &s = serialChannel.tel;
  Channel &w = wifiChannel();
  Channel &m = mqttChannel();
  while (receiveTelemetry(t))
  {
    if (s.enabled && t.seq % s.div == 0)
      protocolWriteTelemetry(t, Serial, s.json);
    if (w.tel.enabled && t.seq % w.tel.div == 0 && wifiHasClients() && wifiCanSend())
      protocolWriteTelemetry(t, w.out, w.tel.json);
    if (m.tel.enabled && t.seq % m.tel.div == 0 && mqttCanSend())
      protocolWriteTelemetry(t, m.out, m.tel.json);
  }
  // Banco de motores: mismas salidas y decimación que la telemetría
  BenchFrame f;
  while (receiveBenchFrame(f))
  {
    if (s.enabled && f.seq % s.div == 0)
      protocolWriteBench(f, Serial, s.json);
    if (w.tel.enabled && f.seq % w.tel.div == 0 && wifiHasClients() && wifiCanSend())
      protocolWriteBench(f, w.out, w.tel.json);
    if (m.tel.enabled && f.seq % m.tel.div == 0 && mqttCanSend())
      protocolWriteBench(f, m.out, m.tel.json);
  }
}

void setup()
{
  Serial.setRxBufferSize(1024);
  Serial.begin(SERIAL_BAUD);

  paramsInit();
  Params p;
  paramsSnapshot(p);

  setupMotors();
  pinMode(BTN_CAL, INPUT_PULLUP);

  if (!setupMPU(p.mpuDlpfMode))
  {
    Console.println(">> ERROR: MPU6050 no responde. Revisar cableado I2C (SDA 41, SCL 42).");
    while (true)
      delay(1000);
  }

  if (loadCalibration())
    Console.println(">> Calibración cargada de memoria.");
  else
    Console.println(">> No existe calibración guardada. Necesitas presionar el botón.");

  setupEncoders();
  lineSetup();
  initNeural(p);
  resetAngleFromAccel();

  startControlTask();
  benchInit();
  wifiInit();
  mqttInit();

  Console.printf("Firmware %s · protocolo v%d\n", FW_VERSION, PROTOCOL_VERSION);
  Console.printf("Parámetros: %s\n", paramsLoadedFromNvs() ? "guardados en NVS" : "de fábrica (config.h)");
  Console.printf("Estructura de control: %s\n", structureName(p.structure));
  const RobotModel rm = robotModel();
  Console.printf("Batería: %uS (K x %.2f, techo de RPM %.0f)\n", p.batCells, batteryScale(p), rpmCeiling(p));
  Console.printf("Modelo del robot: a = %.1f 1/s2, b = %.3f, Ktheta minimo = %.1f con Kx = %.1f\n", rm.a, rm.b,
                 (rm.a + p.sfKX / 60.0f) / rm.b / 6.0f, p.sfKX);
  Console.println("Robot listo. Ponlo vertical para activar el control; botón = calibrar MPU.");
  printHelp();
  protocolHello(Serial);
}

void loop()
{
  if (calibrationButtonPressed())
  {
    Console.println(">> Botón presionado. Deteniendo robot para calibrar...");
    reportPaused(runCalibration());
  }

  // Falla de encoder detectada por la tarea de control: el robot ya quedó en parada
  const ControlFault f = takeControlFault();
  if (f == ControlFault::EncoderLeftSign || f == ControlFault::EncoderRightSign)
    Console.printf(">> FALLA: la rueda %s gira en contra del PWM. Robot en parada. Revisar ENC_%s_SIGN "
                   "en config.h (pestaña Motores: PWM positivo debe dar RPM positiva) y luego Armar.\n",
                   f == ControlFault::EncoderLeftSign ? "IZQUIERDA" : "DERECHA", f == ControlFault::EncoderLeftSign ? "L" : "R");
  else if (f != ControlFault::None)
    Console.printf(">> FALLA: el encoder %s no cuenta con el motor en marcha. Robot en parada. "
                   "Revisar conector y alimentación del encoder (pestaña Motores) y luego Armar.\n",
                   f == ControlFault::EncoderBoth ? "de las DOS ruedas" : (f == ControlFault::EncoderLeft ? "IZQUIERDO" : "DERECHO"));

  pollSerial();
  wifiLoop();
  mqttLoop();
  pumpTelemetry();
  benchLoop();
  delay(5);
}
