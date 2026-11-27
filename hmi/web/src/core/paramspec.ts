/**
 * Presentación de los parámetros del firmware en la HMI.
 *
 * Los rangos, tipos y valores de fábrica vienen del robot (comando `schema`); aquí sólo
 * se decide cómo mostrarlos: nombre legible, grupo, a qué estructura aplican y paso
 * del slider. Un parámetro que el firmware agregue en el futuro aparece solo, en
 * "Otros", sin tocar este archivo.
 */
import type { ParamDesc, Params } from './protocol';

type Structure = 'SpeedOuter' | 'AngleOuter' | 'RpmCascade' | 'StateFeedback';
const PWM_STRUCTURES: Structure[] = ['SpeedOuter', 'AngleOuter'];
const RPM_STRUCTURES: Structure[] = ['RpmCascade', 'StateFeedback'];
const ALL: Structure[] = ['SpeedOuter', 'AngleOuter', 'RpmCascade', 'StateFeedback'];

export interface ParamUi {
  label: string;
  group: string;
  only?: Structure | Structure[]; // sólo tiene efecto con esa(s) estructura(s)
  options?: Record<number, string>; // enteros con nombre (se muestran en un selector)
  /** Estructuras en las que es de los pocos que se tocan al sintonizar (nivel «Esenciales»). */
  essential?: Structure[];
}

/** Nombres legibles de las opciones de los parámetros de tipo enum. */
export const ENUM_LABELS: Record<string, Record<string, string>> = {
  structure: {
    StateFeedback: 'Estados · un lazo de RPM por rueda',
    RpmCascade: 'Cascada RPM · rueda derecha',
    SpeedOuter: 'PID velocidad → ángulo → PWM',
    AngleOuter: 'PID ángulo → velocidad → PWM',
  },
};

/** Niveles de detalle del panel de parámetros. */
export type ParamLevel = 'esenciales' | 'avanzados' | 'todos';

export const GROUPS = [
  'Estructura y referencias',
  'Realimentación de estados',
  'Cascada RPM (M3)',
  'Posición y rumbo (M4)',
  'Conducción',
  'Seguidor de línea',
  'Lazo de ángulo',
  'Lazo de velocidad',
  'Red neuronal (Kp adaptativa)',
  'Actuador y sensor',
  'Seguridad',
  'Otros',
] as const;

const UI: Record<string, ParamUi> = {
  structure: { label: 'Estructura de control', group: 'Estructura y referencias', essential: ALL },
  bat_cells: {
    label: 'Batería en uso',
    group: 'Estructura y referencias',
    only: RPM_STRUCTURES,
    essential: RPM_STRUCTURES,
    options: { 2: 'LiPo 2S · 7.4 V', 3: 'LiPo 3S · 11.1 V' },
  },
  setpoint_angle: { label: 'Ángulo de equilibrio θ₀', group: 'Estructura y referencias', essential: ALL },
  speed_ref: { label: 'Velocidad deseada', group: 'Estructura y referencias', only: 'SpeedOuter' },
  cascade_sign: { label: 'Signo del ángulo', group: 'Estructura y referencias', only: RPM_STRUCTURES },

  sf_k_theta: { label: 'Kθ (ángulo)', group: 'Realimentación de estados', only: 'StateFeedback', essential: ['StateFeedback'] },
  sf_k_omega: { label: 'Kω (velocidad de inclinación)', group: 'Realimentación de estados', only: 'StateFeedback', essential: ['StateFeedback'] },
  sf_k_v: { label: 'Kv (velocidad)', group: 'Realimentación de estados', only: 'StateFeedback', essential: ['StateFeedback'] },
  sf_k_x: { label: 'Kx (posición)', group: 'Realimentación de estados', only: 'StateFeedback', essential: ['StateFeedback'] },
  sf_k_trim: { label: 'Corrección automática de θ₀', group: 'Realimentación de estados', only: 'StateFeedback' },
  sf_k_psi: { label: 'Kψ (rumbo por odometría)', group: 'Realimentación de estados', only: 'StateFeedback' },
  sf_lambda: { label: 'λ del lazo de RPM', group: 'Realimentación de estados', only: 'StateFeedback' },

  k_theta: { label: 'Kθ (aceleración por grado)', group: 'Cascada RPM (M3)', only: 'RpmCascade', essential: ['RpmCascade'] },
  k_omega: { label: 'Kω (aceleración por °/s)', group: 'Cascada RPM (M3)', only: 'RpmCascade', essential: ['RpmCascade'] },
  k_vel: { label: 'Kv (término de velocidad)', group: 'Cascada RPM (M3)', only: 'RpmCascade', essential: ['RpmCascade'] },
  rpm_kp: { label: 'Kp del lazo de RPM', group: 'Cascada RPM (M3)', only: 'RpmCascade' },
  rpm_ki: { label: 'Ki del lazo de RPM', group: 'Cascada RPM (M3)', only: 'RpmCascade' },
  rpm_ff_k: { label: 'Prealimentación K', group: 'Cascada RPM (M3)', only: 'RpmCascade' },
  rpm_ff_b: { label: 'Prealimentación B', group: 'Cascada RPM (M3)', only: 'RpmCascade' },
  rpm_ref_tau: { label: 'Modelo de referencia (τ)', group: 'Cascada RPM (M3)', only: 'RpmCascade' },

  k_x: { label: 'Kx (término de posición)', group: 'Posición y rumbo (M4)', only: 'RpmCascade', essential: ['RpmCascade'] },
  k_psi: { label: 'Kψ (rumbo)', group: 'Posición y rumbo (M4)', only: 'RpmCascade' },
  k_r: { label: 'Kr (giro)', group: 'Posición y rumbo (M4)', only: 'RpmCascade' },

  v_ref_max: { label: 'Velocidad máxima al conducir', group: 'Conducción', only: RPM_STRUCTURES, essential: RPM_STRUCTURES },
  v_accel: { label: 'Rampa de velocidad', group: 'Conducción', only: RPM_STRUCTURES, essential: RPM_STRUCTURES },
  r_ref_max: { label: 'Giro máximo al conducir', group: 'Conducción', only: RPM_STRUCTURES, essential: RPM_STRUCTURES },
  rpm_ref_max: { label: 'RPM deseada máxima', group: 'Conducción', only: RPM_STRUCTURES },
  yaw_sign: { label: 'Sentido del giro', group: 'Conducción', only: RPM_STRUCTURES },

  lf_v: { label: 'Velocidad de crucero', group: 'Seguidor de línea', only: RPM_STRUCTURES, essential: RPM_STRUCTURES },
  lf_kp: { label: 'Kp de giro (por mm de desvío)', group: 'Seguidor de línea', only: RPM_STRUCTURES, essential: RPM_STRUCTURES },
  lf_kd: { label: 'Kd de giro (freno)', group: 'Seguidor de línea', only: RPM_STRUCTURES, essential: RPM_STRUCTURES },
  lf_k_curve: { label: 'Frenar en las curvas', group: 'Seguidor de línea', only: RPM_STRUCTURES },
  lf_black: { label: 'El sensor da 1 sobre negro', group: 'Seguidor de línea', only: RPM_STRUCTURES },
  lf_mirror: { label: 'Invertir el orden de los sensores', group: 'Seguidor de línea', only: RPM_STRUCTURES },

  kp_min: { label: 'Kp mínima', group: 'Lazo de ángulo', only: PWM_STRUCTURES, essential: PWM_STRUCTURES },
  kp_max: { label: 'Kp máxima', group: 'Lazo de ángulo', only: PWM_STRUCTURES, essential: PWM_STRUCTURES },
  kd_angle: { label: 'Kd', group: 'Lazo de ángulo', only: PWM_STRUCTURES, essential: PWM_STRUCTURES },
  ki_angle: { label: 'Ki', group: 'Lazo de ángulo', only: 'AngleOuter', essential: ['AngleOuter'] },
  gyro_deriv: { label: 'Derivada con el giroscopio', group: 'Lazo de ángulo', only: PWM_STRUCTURES },

  kp_v: { label: 'Kp velocidad', group: 'Lazo de velocidad', only: 'SpeedOuter', essential: ['SpeedOuter'] },
  ki_v: { label: 'Ki velocidad', group: 'Lazo de velocidad', only: 'SpeedOuter', essential: ['SpeedOuter'] },
  speed_sign: { label: 'Signo del lazo', group: 'Lazo de velocidad', only: 'SpeedOuter' },
  max_tilt_ref: { label: 'Inclinación máxima pedida', group: 'Lazo de velocidad', only: 'SpeedOuter' },
  kp_speed: { label: 'Kp velocidad (interno)', group: 'Lazo de velocidad', only: 'AngleOuter', essential: ['AngleOuter'] },
  ki_speed: { label: 'Ki velocidad (interno)', group: 'Lazo de velocidad', only: 'AngleOuter' },

  nn_error_band: { label: 'Banda de error', group: 'Red neuronal (Kp adaptativa)', only: PWM_STRUCTURES },
  nn_lr: { label: 'Tasa de aprendizaje', group: 'Red neuronal (Kp adaptativa)', only: PWM_STRUCTURES },
  kp_tau: { label: 'Filtro de Kp (τ)', group: 'Red neuronal (Kp adaptativa)', only: PWM_STRUCTURES },

  pwm_deadband: { label: 'Compensación de zona muerta', group: 'Actuador y sensor', only: PWM_STRUCTURES },
  rpm_win: { label: 'Ventana de medición de RPM', group: 'Actuador y sensor', only: RPM_STRUCTURES },
  mpu_dlpf: {
    label: 'Filtro pasa-bajas del MPU',
    group: 'Actuador y sensor',
    options: { 0: '256 Hz', 1: '188 Hz', 2: '98 Hz', 3: '42 Hz', 4: '20 Hz', 5: '10 Hz', 6: '5 Hz' },
  },

  max_angle: { label: 'Ángulo de caída', group: 'Seguridad' },
  rearm_angle: { label: 'Ángulo de re-armado', group: 'Seguridad' },
};

/** ¿Se muestra el parámetro con la estructura `st` en el nivel `level`? */
export function visibleAt(ui: ParamUi, st: string | undefined, level: ParamLevel): boolean {
  if (level === 'todos') return true;
  if (!appliesTo(ui, st)) return false;
  if (level === 'avanzados') return true;
  return !!ui.essential && (!st || ui.essential.includes(st as Structure));
}

/** Orden de presentación: el de la tabla UI; lo desconocido, al final. */
export function uiOrder(key: string): number {
  const i = Object.keys(UI).indexOf(key);
  return i < 0 ? Number.MAX_SAFE_INTEGER : i;
}

/** ¿El parámetro tiene efecto con la estructura `st`? */
export function appliesTo(ui: ParamUi, st: string | undefined): boolean {
  if (!ui.only || !st) return true;
  return Array.isArray(ui.only) ? ui.only.includes(st as Structure) : ui.only === st;
}

export function uiFor(d: ParamDesc): ParamUi {
  return UI[d.key] ?? { label: d.key, group: 'Otros' };
}

/** Paso "redondo" del slider: ~500 posiciones en el rango. */
export function stepFor(d: ParamDesc): number {
  if (d.type === 'int') return 1;
  const span = (d.max ?? 1) - (d.min ?? 0);
  return 10 ** Math.floor(Math.log10(span / 500));
}

export function decimalsFor(d: ParamDesc): number {
  return Math.max(0, -Math.round(Math.log10(stepFor(d))));
}

export function formatValue(d: ParamDesc, v: Params[string] | undefined): string {
  if (v === undefined) return '—';
  if (typeof v === 'number' && d.type === 'float') return v.toFixed(decimalsFor(d));
  if (typeof v === 'number' && d.type === 'int') return uiFor(d).options?.[v] ?? String(v);
  if (typeof v === 'boolean') return v ? 'sí' : 'no';
  return String(v);
}

export function sameValue(a: Params[string] | undefined, b: Params[string] | undefined): boolean {
  if (typeof a === 'number' && typeof b === 'number') return Math.abs(a - b) < 1e-6;
  return a === b;
}

/**
 * Validación local (la misma que hace el firmware), para avisar antes de enviar.
 * Devuelve un mensaje por clave con problema.
 */
export function validate(schema: ParamDesc[], values: Params): Record<string, string> {
  const errs: Record<string, string> = {};
  for (const d of schema) {
    const v = values[d.key];
    if (v === undefined) continue;
    if ((d.type === 'float' || d.type === 'int') && typeof v === 'number') {
      if (!isFinite(v)) errs[d.key] = 'no es un número';
      else if (d.min !== undefined && v < d.min) errs[d.key] = `mínimo ${d.min}`;
      else if (d.max !== undefined && v > d.max) errs[d.key] = `máximo ${d.max}`;
      else if (d.type === 'int' && !Number.isInteger(v)) errs[d.key] = 'debe ser entero';
    }
  }
  const n = (k: string) => values[k] as number | undefined;
  if (n('kp_min') !== undefined && n('kp_max') !== undefined && n('kp_min')! > n('kp_max')!) {
    errs.kp_min = errs.kp_max = 'Kp mínima debe ser ≤ Kp máxima';
  }
  if (n('rearm_angle') !== undefined && n('max_angle') !== undefined && n('rearm_angle')! >= n('max_angle')!) {
    errs.rearm_angle = errs.max_angle = 'el ángulo de re-armado debe ser menor que el de caída';
  }
  return errs;
}

/** Claves en las que `b` difiere de `a` (sólo las del schema). */
export function diffParams(schema: ParamDesc[], a: Params, b: Params): string[] {
  return schema.filter((d) => d.key in b && !sameValue(a[d.key], b[d.key])).map((d) => d.key);
}
