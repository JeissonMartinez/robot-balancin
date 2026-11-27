#include "params.h"
#include <Preferences.h>
#include <stddef.h>

// Cambiar si se modifica la estructura Params: invalida lo guardado en NVS.
static const uint16_t PARAMS_LAYOUT_VERSION = 6;
// Los campos nuevos se agregan siempre al final: un blob de un layout anterior es un prefijo
// válido del actual. Tamaño de cada layout = posición del primer campo del siguiente.
//   layout 1 (fw ≤ 0.7.x) termina en useGyroDerivative; layout 2 (fw 0.8.x) en rpmRefTauMs;
//   layout 3 (fw 0.9.x) en rRefMax; layout 4 (fw 0.10.x) en sfKTrim; layout 5 (fw 0.11.x) en lfMirror.
static const size_t LAYOUT_SIZES[] = {0, offsetof(Params, cascadeSign), offsetof(Params, kX),
                                      offsetof(Params, sfKTheta), offsetof(Params, lfV), offsetof(Params, batCells)};

enum class ParamType : uint8_t
{
  Float,
  Int,       // uint8_t
  Bool,
  Structure, // ControlStructure, en JSON como texto
  Sign       // float, sólo -1 o +1
};

struct ParamDesc
{
  const char *key;
  ParamType type;
  size_t offset;
  float min, max;
  const char *unit;
  const char *desc;
};

#define P(field) offsetof(Params, field)

static const ParamDesc DESCS[] = {
    {"structure", ParamType::Structure, P(structure), 0, 3, "", "Estructura de control (SpeedOuter / AngleOuter / RpmCascade / StateFeedback). Reinicia el controlador."},
    {"setpoint_angle", ParamType::Float, P(setpointAngle), -10, 10, "°", "Referencia del lazo de ángulo."},
    {"kp_min", ParamType::Float, P(kpMin), 0, 150, "", "Kp mínima que puede elegir la RN."},
    {"kp_max", ParamType::Float, P(kpMax), 0, 150, "", "Kp máxima que puede elegir la RN (= kp_min: Kp fija)."},
    {"kd_angle", ParamType::Float, P(kdAngle), 0, 5, "", "Acción derivativa del lazo de ángulo."},
    {"ki_angle", ParamType::Float, P(kiAngle), 0, 10, "", "Integral del lazo de ángulo (AngleOuter)."},
    {"kp_speed", ParamType::Float, P(kpSpeed), 0, 3, "", "Proporcional del lazo interno de velocidad (AngleOuter)."},
    {"ki_speed", ParamType::Float, P(kiSpeed), 0, 2, "", "Integral del lazo interno de velocidad (AngleOuter)."},
    {"kp_v", ParamType::Float, P(kpV), 0, 0.5, "°/RPM", "Proporcional del lazo externo de velocidad (SpeedOuter)."},
    {"ki_v", ParamType::Float, P(kiV), 0, 0.5, "°/(RPM·s)", "Integral del lazo externo de velocidad (SpeedOuter)."},
    {"speed_sign", ParamType::Sign, P(speedLoopSign), -1, 1, "", "Signo del lazo externo de velocidad (SpeedOuter)."},
    {"speed_ref", ParamType::Float, P(speedRefRpm), -30, 30, "RPM", "Velocidad deseada (SpeedOuter)."},
    {"max_tilt_ref", ParamType::Float, P(maxTiltRefDeg), 0, 10, "°", "Límite del ángulo deseado que pide el lazo de velocidad."},
    {"pwm_deadband", ParamType::Float, P(pwmDeadband), 0, 40, "PWM", "Compensación de zona muerta (0 = desactivada)."},
    {"nn_error_band", ParamType::Float, P(nnErrorBand), 0, 5, "°", "La RN sube Kp si |e| supera esta banda y la baja si no."},
    {"nn_lr", ParamType::Float, P(nnLearningRate), 0, 3, "", "Tasa de aprendizaje de la RN."},
    {"kp_tau", ParamType::Float, P(kpFilterTau), 0, 2, "s", "Constante de tiempo del filtro de Kp."},
    {"max_angle", ParamType::Float, P(maxAngle), 10, 60, "°", "Ángulo de caída: motores off."},
    {"rearm_angle", ParamType::Float, P(rearmAngle), 1, 15, "°", "Ángulo de reactivación del control."},
    {"mpu_dlpf", ParamType::Int, P(mpuDlpfMode), 0, 6, "", "Filtro del MPU6050: 0=256, 1=188, 2=98, 3=42, 4=20, 5=10, 6=5 Hz."},
    {"gyro_deriv", ParamType::Bool, P(useGyroDerivative), 0, 1, "", "Derivada con el giroscopio (-ω) en vez de diferenciar el error."},
    {"cascade_sign", ParamType::Sign, P(cascadeSign), -1, 1, "", "Signo del ángulo (RpmCascade y StateFeedback): -1 = el ángulo es negativo con el robot inclinado hacia adelante."},
    {"k_theta", ParamType::Float, P(kTheta), 0, 400, "RPM/s/°", "Aceleración de rueda por grado de error (RpmCascade)."},
    {"k_omega", ParamType::Float, P(kOmega), 0, 40, "RPM/s/(°/s)", "Aceleración de rueda por °/s del giroscopio (RpmCascade)."},
    {"k_vel", ParamType::Float, P(kVel), 0, 10, "1/s", "Término de velocidad: acelera en el sentido de la marcha para inclinarse y frenar (RpmCascade)."},
    {"rpm_ref_max", ParamType::Float, P(rpmRefMax), 5, 100, "RPM", "Tope de la RPM deseada. Además nunca pasa del techo de la batería en uso (≈ 50 RPM en 2S, ≈ 77 en 3S)."},
    {"rpm_kp", ParamType::Float, P(rpmKp), 0, 20, "PWM/RPM", "Proporcional del lazo de RPM (RpmCascade)."},
    {"rpm_ki", ParamType::Float, P(rpmKi), 0, 2000, "PWM/(RPM·s)", "Integral del lazo de RPM (RpmCascade)."},
    {"rpm_ff_k", ParamType::Float, P(rpmFfK), 0.05, 1, "RPM/PWM", "Prealimentación: pendiente de la recta RPM–PWM (M0)."},
    {"rpm_ff_b", ParamType::Float, P(rpmFfB), 0, 20, "RPM", "Prealimentación: desplazamiento de la recta (zona muerta)."},
    {"rpm_win", ParamType::Int, P(rpmWinMs), 5, 40, "ms", "Ventana de medición de la RPM (múltiplo de 5 ms). RpmCascade y StateFeedback."},
    {"rpm_ref_tau", ParamType::Int, P(rpmRefTauMs), 0, 100, "ms", "Modelo de referencia del lazo de RPM (0 = sin modelo)."},
    {"k_x", ParamType::Float, P(kX), 0, 200, "RPM/s/vuelta", "Término de posición: devuelve el robot a su sitio (mismo sentido que el desplazamiento)."},
    {"v_ref_max", ParamType::Float, P(vRefMax), 0, 80, "RPM", "Velocidad máxima que se puede pedir al conducir."},
    {"v_accel", ParamType::Float, P(vAccel), 1, 100, "RPM/s", "Rampa de la velocidad pedida."},
    {"k_psi", ParamType::Float, P(kPsi), 0, 40, "PWM/°", "Rumbo: corrección del izquierdo por grado de desvío."},
    {"k_r", ParamType::Float, P(kR), 0, 20, "PWM/(°/s)", "Rumbo: corrección del izquierdo por °/s de giro no pedido."},
    {"yaw_sign", ParamType::Sign, P(yawSign), -1, 1, "", "RpmCascade: signo de la corrección de rumbo (si gira cada vez más, invertir). StateFeedback: invierte el sentido del giro."},
    {"r_ref_max", ParamType::Float, P(rRefMax), 0, 90, "°/s", "Giro máximo que se puede pedir al conducir."},
    {"sf_k_theta", ParamType::Float, P(sfKTheta), 0, 300, "RPM/s/°", "Kθ: aceleración de rueda por grado de inclinación (StateFeedback)."},
    {"sf_k_omega", ParamType::Float, P(sfKOmega), 0, 40, "RPM/s/(°/s)", "Kω: aceleración de rueda por °/s de inclinación (StateFeedback)."},
    {"sf_k_v", ParamType::Float, P(sfKV), 0, 10, "1/s", "Kv: término de velocidad, en el sentido de la marcha (StateFeedback)."},
    {"sf_k_x", ParamType::Float, P(sfKX), 0, 300, "RPM/s/vuelta", "Kx: término de posición, en el sentido del desplazamiento (StateFeedback)."},
    {"sf_lambda", ParamType::Float, P(sfLambdaMs), 20, 200, "ms", "λ del lazo de RPM de cada rueda: menor = lazo más rápido (StateFeedback)."},
    {"sf_k_psi", ParamType::Float, P(sfKPsi), 0, 3, "RPM/°", "Rumbo: diferencia de RPM entre ruedas por grado de desvío, con la odometría (StateFeedback)."},
    {"sf_k_trim", ParamType::Float, P(sfKTrim), 0, 3, "°/s/vuelta", "Corrección automática de θ0 con el robot quieto (0 = apagada). StateFeedback."},
    {"lf_v", ParamType::Float, P(lfV), 0, 80, "RPM", "Seguidor de línea: velocidad de crucero (la limita v_ref_max)."},
    {"lf_kp", ParamType::Float, P(lfKp), 0, 5, "°/s/mm", "Seguidor de línea: giro por milímetro de desvío."},
    {"lf_kd", ParamType::Float, P(lfKd), 0, 1, "°/s/(mm/s)", "Seguidor de línea: freno del giro (derivada de la posición de la línea)."},
    {"lf_k_curve", ParamType::Float, P(lfKCurve), 0, 0.8, "", "Seguidor de línea: cuánto baja la velocidad con el desvío (0 = velocidad constante)."},
    {"lf_black", ParamType::Bool, P(lfBlackHigh), 0, 1, "", "Seguidor de línea: el sensor entrega 1 sobre negro (no: entrega 0)."},
    {"lf_mirror", ParamType::Bool, P(lfMirror), 0, 1, "", "Seguidor de línea: invertir el orden de los sensores (si gira hacia el lado contrario de la línea)."},
    {"bat_cells", ParamType::Int, P(batCells), 2, 3, "S", "Batería en uso: 2 = LiPo 2S (7.4 V), 3 = LiPo 3S (11.1 V). Escala el modelo de los motores y el techo de RPM."},
};
static const size_t N_DESCS = sizeof(DESCS) / sizeof(DESCS[0]);

#undef P

static Params active;
static uint32_t version = 0;
static bool fromNvs = false;
static portMUX_TYPE paramsMux = portMUX_INITIALIZER_UNLOCKED;

// ---------------------------------------------------------------------------------
// Acceso genérico a un campo por su descriptor (como float, para validar rangos)
// ---------------------------------------------------------------------------------
static float readField(const Params &p, const ParamDesc &d)
{
  const uint8_t *base = reinterpret_cast<const uint8_t *>(&p) + d.offset;
  switch (d.type)
  {
  case ParamType::Int:
    return *reinterpret_cast<const uint8_t *>(base);
  case ParamType::Bool:
    return *reinterpret_cast<const bool *>(base) ? 1 : 0;
  case ParamType::Structure:
    return (float)(int)*reinterpret_cast<const ControlStructure *>(base);
  default:
    return *reinterpret_cast<const float *>(base);
  }
}

static void writeField(Params &p, const ParamDesc &d, float v)
{
  uint8_t *base = reinterpret_cast<uint8_t *>(&p) + d.offset;
  switch (d.type)
  {
  case ParamType::Int:
    *reinterpret_cast<uint8_t *>(base) = (uint8_t)v;
    break;
  case ParamType::Bool:
    *reinterpret_cast<bool *>(base) = v != 0;
    break;
  case ParamType::Structure:
    *reinterpret_cast<ControlStructure *>(base) = (ControlStructure)(int)v;
    break;
  default:
    *reinterpret_cast<float *>(base) = v;
  }
}

static const ParamDesc *findDesc(const char *key)
{
  for (size_t i = 0; i < N_DESCS; i++)
    if (strcmp(DESCS[i].key, key) == 0)
      return &DESCS[i];
  return nullptr;
}

const char *structureName(ControlStructure s)
{
  switch (s)
  {
  case ControlStructure::SpeedOuter:
    return "SpeedOuter";
  case ControlStructure::RpmCascade:
    return "RpmCascade";
  case ControlStructure::StateFeedback:
    return "StateFeedback";
  default:
    return "AngleOuter";
  }
}

static bool parseStructure(const char *name, ControlStructure &out)
{
  if (strcmp(name, "SpeedOuter") == 0)
    out = ControlStructure::SpeedOuter;
  else if (strcmp(name, "AngleOuter") == 0)
    out = ControlStructure::AngleOuter;
  else if (strcmp(name, "RpmCascade") == 0)
    out = ControlStructure::RpmCascade;
  else if (strcmp(name, "StateFeedback") == 0)
    out = ControlStructure::StateFeedback;
  else
    return false;
  return true;
}

// Rangos de cada campo y reglas entre campos.
static bool validate(const Params &p, String &err)
{
  for (size_t i = 0; i < N_DESCS; i++)
  {
    const ParamDesc &d = DESCS[i];
    float v = readField(p, d);
    if (!isfinite(v) || v < d.min || v > d.max)
    {
      err = String(d.key) + " fuera de rango [" + String(d.min, 3) + ", " + String(d.max, 3) + "]";
      return false;
    }
    if (d.type == ParamType::Sign && v != 1.0f && v != -1.0f)
    {
      err = String(d.key) + " debe ser -1 o 1";
      return false;
    }
  }
  if (p.kpMin > p.kpMax)
  {
    err = "kp_min debe ser <= kp_max";
    return false;
  }
  if (p.rearmAngle >= p.maxAngle)
  {
    err = "rearm_angle debe ser < max_angle";
    return false;
  }
  return true;
}

Params paramsFactory()
{
  Params p;
  p.structure = CONTROL_STRUCTURE;
  p.setpointAngle = SETPOINT_ANGLE;
  p.kpMin = KP_MIN;
  p.kpMax = KP_MAX;
  p.kdAngle = KD_ANGLE;
  p.kiAngle = KI_ANGLE;
  p.kpSpeed = KP_SPEED;
  p.kiSpeed = KI_SPEED;
  p.kpV = KP_V;
  p.kiV = KI_V;
  p.speedLoopSign = SPEED_LOOP_SIGN;
  p.speedRefRpm = SPEED_REF_RPM;
  p.maxTiltRefDeg = MAX_TILT_REF_DEG;
  p.pwmDeadband = PWM_DEADBAND;
  p.nnErrorBand = NN_ERROR_BAND;
  p.nnLearningRate = NN_LEARNING_RATE;
  p.kpFilterTau = KP_FILTER_TAU;
  p.maxAngle = MAX_ANGLE;
  p.rearmAngle = REARM_ANGLE;
  p.mpuDlpfMode = MPU_DLPF_MODE;
  p.useGyroDerivative = USE_GYRO_DERIVATIVE;
  p.cascadeSign = CASCADE_SIGN;
  p.kTheta = K_THETA;
  p.kOmega = K_OMEGA;
  p.kVel = K_VEL;
  p.rpmRefMax = RPM_REF_MAX;
  p.rpmKp = RPM_KP_DEFAULT;
  p.rpmKi = RPM_KI_DEFAULT;
  p.rpmFfK = RPM_FF_K_DEFAULT;
  p.rpmFfB = RPM_FF_B_DEFAULT;
  p.rpmWinMs = RPM_WIN_MS_DEFAULT;
  p.rpmRefTauMs = RPM_REF_TAU_MS_DEFAULT;
  p.kX = K_X;
  p.vRefMax = V_REF_MAX;
  p.vAccel = V_ACCEL;
  p.kPsi = K_PSI;
  p.kR = K_R;
  p.yawSign = YAW_SIGN;
  p.rRefMax = R_REF_MAX;
  p.sfKTheta = SF_K_THETA;
  p.sfKOmega = SF_K_OMEGA;
  p.sfKV = SF_K_V;
  p.sfKX = SF_K_X;
  p.sfLambdaMs = SF_LAMBDA_MS;
  p.sfKPsi = SF_K_PSI;
  p.sfKTrim = SF_K_TRIM;
  p.lfV = LF_V;
  p.lfKp = LF_KP;
  p.lfKd = LF_KD;
  p.lfKCurve = LF_K_CURVE;
  p.lfBlackHigh = LF_BLACK_HIGH;
  p.lfMirror = LF_MIRROR;
  p.batCells = BAT_CELLS_DEFAULT;
  return p;
}

static void commit(const Params &p)
{
  portENTER_CRITICAL(&paramsMux);
  active = p;
  version++;
  portEXIT_CRITICAL(&paramsMux);
}

void paramsInit()
{
  Params p = paramsFactory();
  fromNvs = false;

  Preferences prefs;
  prefs.begin("params", true);
  const uint16_t layout = prefs.getUShort("layout", 0);
  const size_t len = prefs.getBytesLength("blob");
  size_t take = 0;
  if (layout == PARAMS_LAYOUT_VERSION && len == sizeof(Params))
    take = sizeof(Params);
  else if (layout >= 1 && layout < PARAMS_LAYOUT_VERSION && len >= LAYOUT_SIZES[layout] &&
           len <= LAYOUT_SIZES[layout] + 4)
    take = LAYOUT_SIZES[layout]; // migración: lo guardado + valores de fábrica para lo nuevo
  if (take)
  {
    Params stored = paramsFactory();
    uint8_t raw[sizeof(Params)];
    prefs.getBytes("blob", raw, len);
    memcpy(&stored, raw, take);
    // Lo guardado con fw ≤ 0.9.x no conocía StateFeedback: al migrar, la estructura toma el valor
    // de fábrica. Al guardar de nuevo ya queda la elegida. El tope de la RPM deseada guardado (60)
    // saturaba el lazo de RPM: se baja al de fábrica.
    if (layout < 4)
    {
      stored.structure = CONTROL_STRUCTURE;
      stored.rpmRefMax = min(stored.rpmRefMax, RPM_REF_MAX);
    }
    String err;
    if (validate(stored, err))
    {
      p = stored;
      fromNvs = true;
    }
  }
  prefs.end();

  commit(p);
}

bool paramsLoadedFromNvs()
{
  return fromNvs;
}

uint32_t paramsSnapshot(Params &out)
{
  portENTER_CRITICAL(&paramsMux);
  out = active;
  uint32_t v = version;
  portEXIT_CRITICAL(&paramsMux);
  return v;
}

bool paramsApplyJson(JsonObjectConst in, String &err)
{
  Params cand;
  paramsSnapshot(cand);

  for (JsonPairConst kv : in)
  {
    const ParamDesc *d = findDesc(kv.key().c_str());
    if (!d)
    {
      err = String("parámetro desconocido: ") + kv.key().c_str();
      return false;
    }
    JsonVariantConst v = kv.value();
    switch (d->type)
    {
    case ParamType::Structure:
    {
      ControlStructure s;
      if (!v.is<const char *>() || !parseStructure(v.as<const char *>(), s))
      {
        err = String(d->key) + " debe ser \"SpeedOuter\", \"AngleOuter\", \"RpmCascade\" o \"StateFeedback\"";
        return false;
      }
      writeField(cand, *d, (float)(int)s);
      break;
    }
    case ParamType::Bool:
      if (!v.is<bool>())
      {
        err = String(d->key) + " debe ser true o false";
        return false;
      }
      writeField(cand, *d, v.as<bool>() ? 1 : 0);
      break;
    case ParamType::Int:
      if (!v.is<int>())
      {
        err = String(d->key) + " debe ser entero";
        return false;
      }
      {
        int iv = v.as<int>();
        if (iv < d->min || iv > d->max)
        {
          err = String(d->key) + " fuera de rango [" + String((int)d->min) + ", " + String((int)d->max) + "]";
          return false;
        }
        writeField(cand, *d, iv);
      }
      break;
    default:
      if (!v.is<float>())
      {
        err = String(d->key) + " debe ser numérico";
        return false;
      }
      writeField(cand, *d, v.as<float>());
    }
  }

  if (!validate(cand, err))
    return false;
  commit(cand);
  return true;
}

void paramsRestoreFactory()
{
  commit(paramsFactory());
}

bool paramsSave()
{
  Params p;
  paramsSnapshot(p);
  Preferences prefs;
  if (!prefs.begin("params", false))
    return false;
  bool ok = prefs.putBytes("blob", &p, sizeof(Params)) == sizeof(Params);
  ok = ok && prefs.putUShort("layout", PARAMS_LAYOUT_VERSION) == sizeof(uint16_t);
  prefs.end();
  if (ok)
    fromNvs = true;
  return ok;
}

static void putValue(JsonObject out, const Params &p, const ParamDesc &d)
{
  float v = readField(p, d);
  switch (d.type)
  {
  case ParamType::Structure:
    out[d.key] = structureName((ControlStructure)(int)v);
    break;
  case ParamType::Bool:
    out[d.key] = v != 0;
    break;
  case ParamType::Int:
    out[d.key] = (int)v;
    break;
  default:
    out[d.key] = v;
  }
}

void paramsToJson(const Params &p, JsonObject out)
{
  for (size_t i = 0; i < N_DESCS; i++)
    putValue(out, p, DESCS[i]);
}

void paramsSchemaToJson(JsonArray out)
{
  static const char *TYPE_NAMES[] = {"float", "int", "bool", "enum", "sign"};
  Params def = paramsFactory();
  for (size_t i = 0; i < N_DESCS; i++)
  {
    const ParamDesc &d = DESCS[i];
    JsonObject o = out.add<JsonObject>();
    o["key"] = d.key;
    o["type"] = TYPE_NAMES[(int)d.type];
    if (d.type == ParamType::Structure)
    {
      JsonArray opts = o["options"].to<JsonArray>();
      opts.add("SpeedOuter");
      opts.add("AngleOuter");
      opts.add("RpmCascade");
      opts.add("StateFeedback");
    }
    else
    {
      o["min"] = d.min;
      o["max"] = d.max;
    }
    JsonDocument tmp; // valor de fábrica con el mismo tipo JSON que en "params"
    putValue(tmp.to<JsonObject>(), def, d);
    o["def"] = tmp[d.key];
    o["unit"] = d.unit;
    o["desc"] = d.desc;
  }
}
