"""Robot simulado en la estructura StateFeedback: la misma ley del firmware
(src/state_feedback.cpp) sobre el modelo no lineal del diseño (taller2_diseno.ipynb, B.1).

Planta (θ > 0: inclinado hacia adelante; α: aceleración de la rueda respecto al cuerpo):
    θ'' = [B·g·sen θ + r·B·sen θ·θ'² − r·(B·cos θ + r·A)·α] / (C + 2·r·B·cos θ + r²·A)
Cada rueda es el motor identificado (recta por sentido RPM = K·|PWM| − N0, τ ≈ 20 ms) con su
lazo de RPM. El giro sale de la diferencia entre ruedas: ω_z = (v_der − v_izq)/vía.
Línea simulada (seguidor de línea, src/line_follow.cpp): la línea serpentea con una curvatura que
depende de lo recorrido. `line_h` es el rumbo de la línea respecto al robot y `line_e` su posición
bajo el sensor, que va LINE_D_MM adelante del eje:
    h' = giro del robot + v·curvatura(x)      e' = v·sen h + d·h'
El ángulo que «mide» el robot es −θ en grados (convenio del firmware: θ < 0 = adelante) más
`theta0_error`, para probar la corrección automática de θ0.
Sin tiempo real: lo maneja DemoTransport. Se prueba en tests/test_demo_state.py.
"""
from __future__ import annotations

import math
import random

from .demo_bench import RpmLoop

G = 9.81
# Geometría del diseño (taller2_diseno.ipynb)
M_W, R_WHEEL, M_B, L_COM, I_B = 0.030, 0.034, 0.600, 0.070, 1.0e-3
A_ = 2 * M_W + 2 * (0.5 * M_W * R_WHEEL**2) / R_WHEEL**2 + M_B
B_ = M_B * L_COM
C_ = I_B + M_B * L_COM**2
TRACK = 0.116
# Modelo de cada rueda (config.h): kFwd, n0Fwd, kBack, n0Back, tau, cuentas por vuelta
WHEELS = ((0.24194, 2.06852, 0.26134, 2.51947, 0.02038, 2499.0),   # izquierda
          (0.25822, 1.88120, 0.26156, 1.88786, 0.01993, 2489.3))   # derecha
MOTOR_ID_V, CELL_V, CEIL_FRAC = 7.51, 3.75, 0.85   # batería (config.h)
CONTROL_MS = 5
PICKUP_S = 1.5
DIST_STD = 0.6     # rad/s², perturbación constante en cada período de 20 ms
RPM_FILTER_TAU = 0.0467
DRIVE_TIMEOUT_S = 1.0
HOME_GAIN = 0.5
X_ERR_MAX = 1.0
TRIM_MAX = 4.0
TURN_MAX_RPM = 12.0
CM_PER_TURN = 2 * math.pi * 0.0325 * 100          # el firmware usa el radio medido (config.h)
LINE_PITCH_MM = 9.525
LINE_WIDTH_MM = 19.0
LINE_D_MM = 40.0
LINE_LOST_STOP_S = 1.5
DEG_PER_TURN_DIFF = 360.0 * 0.0325 / TRACK
RPM_PER_DPS = (TRACK / 2) / 0.0325 / 6.0


def _approach(cur: float, target: float, step: float) -> float:
    return min(cur + step, target) if target > cur else max(cur - step, target)


def bat_scale(p: dict) -> float:
    """Factor de K por la batería en uso (robot_model.h)."""
    return p.get("bat_cells", 2) * CELL_V / MOTOR_ID_V


def rpm_limit(p: dict) -> float:
    s = bat_scale(p)
    free = min(min(w[0], w[2]) * s * 255 - max(w[1], w[3]) for w in WHEELS)
    return min(p["rpm_ref_max"], CEIL_FRAC * free)


def _clip(v: float, lim: float) -> float:
    return max(-lim, min(lim, v))


class SimState:
    def __init__(self, theta0_error: float = 0.0):
        self.theta0_error = theta0_error  # ° que el ángulo medido marca en el equilibrio real
        self.encoders_ok = True
        self.battery_cells = 2            # batería realmente instalada (None: la que diga bat_cells)           # False: los encoders dejan de contar (falla de la sesión 64)
        self.th = math.radians(3.0)       # rad, + adelante
        self.om = 0.0
        self.wheels = [0.0, 0.0]          # RPM relativas al cuerpo: izq, der
        self.turns = [0.0, 0.0]           # giro real de cada rueda [vueltas]
        self.counts = [0, 0]              # lo que ve el encoder
        self.active = False
        self.down_time = PICKUP_S
        self.loops = [RpmLoop(), RpmLoop()]
        self.u = (0, 0)
        self.t = 0.0
        self.rpm_f = [0.0, 0.0]
        self._last = [0.0, 0.0]
        self._ms = 0
        self.fault = False
        self._watch = [0.0, 0.0]
        self._watch_c = [0, 0]
        self._win = [[0, 0.0, 0, 0], [0, 0.0, 0, 0]]  # ms, Σ|PWM|·ms, recorrido, cuenta anterior
        self.v_cmd = self.r_cmd = 0.0
        self.cmd_t = -10.0
        self.homing = False
        # seguidor de línea
        self.auto = False
        self.line_mode = 0            # 0 manual, 1 seguir, 2 buscar, 3 detenido
        self.line_e = self.line_h = 0.0
        self.line_last = self.line_de = 0.0
        self.line_lost = 0.0
        self.line_bits = 0
        self.line_seen = True
        self._psi_prev = 0.0
        self._reset_control()

    # ------------------------------------------------------------ seguidor de línea
    def set_auto(self, on: bool) -> str | None:
        """Como el comando "auto" del firmware. Devuelve el error, si lo hay."""
        if on and not self.active:
            return "el robot no está controlando: ponerlo vertical primero"
        if on and not self.line_seen:
            return "el sensor no ve la línea: poner el robot sobre la línea"
        self.auto = on
        if not on:
            self.v_cmd = self.r_cmd = 0.0
        return None

    def _line(self, p: dict, dt: float):
        """Mueve la línea bajo el sensor, la lee y, en automático, pone el mando de conducción."""
        v_mm = sum(self.wheels) / 2 / 60 * 2 * math.pi * 32.5
        yaw = (self.psi - self._psi_prev) / dt            # °/s, + izquierda (lo que pidió el mando)
        self._psi_prev = self.psi
        curv = 2.0 * math.sin(2 * math.pi * self.x * CM_PER_TURN / 180)   # °/cm: radio mínimo ≈ 29 cm
        h_dot = yaw + v_mm / 10 * curv
        self.line_h += h_dot * dt
        e_prev = self.line_e
        self.line_e += (v_mm * math.sin(math.radians(self.line_h)) + LINE_D_MM * math.radians(h_dot)) * dt
        # lectura digital
        self.line_bits, pos = 0, []
        for k in range(8):
            x = (k - 3.5) * LINE_PITCH_MM
            if abs(x - self.line_e) < LINE_WIDTH_MM / 2:
                self.line_bits |= 1 << k
                pos.append(x)
        was_seen, self.line_seen = self.line_seen, bool(pos)
        e = 0.0
        if pos:
            e = sum(pos) / len(pos)
            de = (e - self.line_last) / dt if was_seen else 0.0
            self.line_de += (de - self.line_de) * dt / (0.03 + dt)
            self.line_last = e
        else:
            self.line_de = 0.0
        # modo
        if not self.auto:
            self.line_mode, self.line_lost = 0, 0.0
        elif pos:
            self.line_mode, self.line_lost = 1, 0.0
            r = _clip(-(p["lf_kp"] * e + p["lf_kd"] * self.line_de), p["r_ref_max"])
            v = p["lf_v"] * (1 - p["lf_k_curve"] * min(1.0, abs(e) / (3.5 * LINE_PITCH_MM)))
            self.v_cmd, self.r_cmd, self.homing, self.cmd_t = v, r, False, self.t
        elif self.line_mode == 3 or self.line_lost >= LINE_LOST_STOP_S:
            self.line_mode = 3
            self.v_cmd = self.r_cmd = 0.0
        else:
            self.line_mode = 2
            self.line_lost += dt
            self.v_cmd, self.r_cmd, self.cmd_t = p["lf_v"] / 2, (-1 if self.line_last > 0 else 1) * p["r_ref_max"], self.t

    # ------------------------------------------------------------ conducción
    def drive(self, v: float, r: float):
        self.v_cmd, self.r_cmd, self.homing, self.cmd_t = float(v), float(r), False, self.t

    def home(self):
        self.v_cmd = self.r_cmd = 0.0
        self.homing = True

    def _reset_control(self):
        for lp in self.loops:
            lp.reset()
        self.v = self.accel = 0.0
        self.ring: list[tuple[float, int, int]] = []
        self.c0 = list(self.counts)
        self.x = self.x_ref = self.v_ref = 0.0
        self.psi = self.psi_ref = self.r_ref = self.turn = 0.0
        self.trim = 0.0
        self.auto = False
        self.line_mode = 0
        self._psi_prev = 0.0
        self.meas = [0.0, 0.0]
        self.v_cmd = self.r_cmd = 0.0
        self.homing = False

    def _wheel(self, i: int, p: dict, ref: float, dt: float) -> float:
        kf, n0f, kb, n0b, tau, _ = WHEELS[i]
        k, n0 = (kf, n0f) if ref >= 0 else (kb, n0b)
        k *= bat_scale(p)
        l_total = 0.5e-3 * CONTROL_MS + 0.5e-3 * p["rpm_win"]
        kp = tau / (k * (p["sf_lambda"] * 1e-3 + l_total))
        cfg = {"kp": kp, "ki": kp / tau, "ff": True, "ff_k": k, "ff_b": n0, "i_max": 255.0, "ref_tau_ms": 0,
               "ff_blend": 1.0, "reset_sign": False}
        return self.loops[i].step(cfg, ref, self.meas[i], dt)

    def _control(self, p: dict, angle: float, rate: float, dt: float) -> tuple[int, int]:
        self.ring.append((self.t, self.counts[0], self.counts[1]))
        self.ring = self.ring[-16:]
        back = max(1, (p["rpm_win"] + CONTROL_MS // 2) // CONTROL_MS)
        self.meas = [0.0, 0.0]
        if len(self.ring) > back:
            t0, *c_old = self.ring[-1 - back]
            if self.t > t0:
                self.meas = [(self.counts[i] - c_old[i]) / WHEELS[i][5] / (self.t - t0) * 60 for i in range(2)]
        tl, tr = ((self.counts[i] - self.c0[i]) / WHEELS[i][5] for i in range(2))
        self.x = 0.5 * (tl + tr)
        s = p["yaw_sign"]
        self.psi = s * (tr - tl) * DEG_PER_TURN_DIFF
        self._line(p, dt)
        # conducción
        if not self.homing and (self.v_cmd or self.r_cmd) and self.t - self.cmd_t > DRIVE_TIMEOUT_S:
            self.v_cmd = self.r_cmd = 0.0
        if self.homing and abs(self.x_ref) < 0.005 and abs(self.v_ref) < 0.5:
            self.homing = False
        vc = _clip(-HOME_GAIN * self.x_ref * 60, p["v_ref_max"] / 2) if self.homing else self.v_cmd
        vc = _clip(vc, p["v_ref_max"])
        rc = _clip(self.r_cmd, p["r_ref_max"])
        self.v_ref = _approach(self.v_ref, vc, p["v_accel"] * dt)
        self.r_ref = _approach(self.r_ref, rc, 2 * p["r_ref_max"] * dt)
        self.x_ref += self.v_ref / 60 * dt
        self.psi_ref += self.r_ref * dt
        # error de posición acotado
        ex = self.x - self.x_ref
        if abs(ex) > X_ERR_MAX:
            ex = math.copysign(X_ERR_MAX, ex)
            self.x_ref = self.x - ex
        # corrección de θ0 con el robot quieto
        if abs(self.v_ref) < 0.5 and abs(vc) < 0.5 and abs(self.r_ref) < 0.5 and p["sf_k_trim"] > 0:
            self.trim = _clip(self.trim - p["sf_k_trim"] * ex * dt, TRIM_MAX)
        # realimentación de estados
        theta = p["cascade_sign"] * (angle - p["setpoint_angle"]) - self.trim
        omega = p["cascade_sign"] * rate
        self.accel = (p["sf_k_theta"] * theta + p["sf_k_omega"] * omega + p["sf_k_v"] * (self.v - self.v_ref)
                      + p["sf_k_x"] * ex)
        self.v = _clip(self.v + self.accel * dt, rpm_limit(p))
        # giro
        self.turn = _clip(self.r_ref * RPM_PER_DPS + p["sf_k_psi"] * (self.psi_ref - self.psi), TURN_MAX_RPM)
        d = s * self.turn
        return round(self._wheel(0, p, self.v - d, dt)), round(self._wheel(1, p, self.v + d, dt))

    def _watchdog(self, dt_ms: int) -> bool:
        """Vigilancia de encoders del firmware (ventana larga y racha de PWM alto)."""
        bad = False
        for i in range(2):
            w = self._win[i]
            w[0] += dt_ms
            w[1] += abs(self.u[i]) * dt_ms
            w[2] += abs(self.counts[i] - w[3])
            w[3] = self.counts[i]
            if w[0] >= 1500:
                bad |= w[1] / w[0] >= 30 and w[2] < 8
                w[0] = w[1] = w[2] = 0
            if abs(self.u[i]) < 90 or abs(self.counts[i] - self._watch_c[i]) >= 8:
                self._watch[i], self._watch_c[i] = 0.0, self.counts[i]
            else:
                self._watch[i] += dt_ms
                bad |= self._watch[i] >= 400
        return bad

    def step(self, p: dict, estop: bool, dt: float = 0.02) -> tuple[dict, bool]:
        """Avanza 20 ms (4 ciclos de control de 5 ms, física a 1 ms)."""
        fell = False
        dist = random.gauss(0, DIST_STD)
        stop = estop or self.fault
        for _ in range(int(dt * 1000)):
            self._ms += 1
            self.t += 0.001
            angle = -math.degrees(self.th) + self.theta0_error + random.gauss(0, 0.03)
            rate = -math.degrees(self.om) + random.gauss(0, 0.5)
            if stop and self.active:
                self.active = False
            if not self.active:
                self.auto = False
            if not self.active:
                self.down_time += 0.001
                if not stop and self.down_time >= PICKUP_S and abs(self.th) > math.radians(5):
                    self.th, self.om, self.wheels = math.radians(random.uniform(-3, 3)), 0.0, [0.0, 0.0]
                if not stop and abs(angle) < p["rearm_angle"]:
                    self.active = True
                    self._reset_control()
                    self._win = [[0, 0.0, 0, c] for c in self.counts]
                    self._watch = [0.0, 0.0]
            if self._ms % CONTROL_MS == 0:
                self.u = self._control(p, angle, rate, CONTROL_MS / 1000) if self.active else (0, 0)
                if self.active and self._watchdog(CONTROL_MS):
                    self.active, self.fault, stop = False, True, True
                    self.u = (0, 0)
            prev = sum(self.wheels) / 2
            for i, u in enumerate(self.u):
                kf, n0f, kb, n0b, tau, cpr = WHEELS[i]
                k, n0 = (kf, n0f) if u >= 0 else (kb, n0b)
                k *= self.battery_cells * CELL_V / MOTOR_ID_V   # el motor real, con la batería que tiene puesta
                target = math.copysign(max(0.0, k * abs(u) - n0), u) if u else 0.0
                self.wheels[i] += (target - self.wheels[i]) * 0.001 / (0.012 if u == 0 else tau)
                self.turns[i] += self.wheels[i] / 60 * 0.001
                if self.encoders_ok:
                    self.counts[i] = int(self.turns[i] * cpr)
            alpha = (sum(self.wheels) / 2 - prev) / 0.001 * 2 * math.pi / 60  # rad/s², rueda media
            if self.active:
                s, c = math.sin(self.th), math.cos(self.th)
                th_dd = ((B_ * G * s + R_WHEEL * B_ * s * self.om**2 - R_WHEEL * (B_ * c + R_WHEEL * A_) * alpha)
                         / (C_ + 2 * R_WHEEL * B_ * c + R_WHEEL**2 * A_)) + dist
                self.om += th_dd * 0.001
                self.th += self.om * 0.001
                if abs(math.degrees(self.th)) > p["max_angle"]:
                    self.active, fell, self.down_time = False, True, 0.0
                    self.th, self.om = math.copysign(math.radians(60), self.th), 0.0
            for i in range(2):
                rpm_now = (self.turns[i] - self._last[i]) / 0.001 * 60 if self.encoders_ok else 0.0
                self._last[i] = self.turns[i]
                self.rpm_f[i] += (rpm_now - self.rpm_f[i]) * 0.001 / (RPM_FILTER_TAU + 0.001)

        act = self.active
        lp = self.loops
        yaw_true = math.degrees((self.wheels[1] - self.wheels[0]) / 60 * 2 * math.pi * 0.0325 / TRACK)
        frame = {
            "ang": round(-math.degrees(self.th) + self.theta0_error + random.gauss(0, 0.05), 2),
            "ref": round(p["setpoint_angle"] + p["cascade_sign"] * self.trim, 2),
            "w": round(-math.degrees(self.om), 1), "pwm": float(self.u[1] if act else 0),
            "pwmM": float(self.u[0] if act else 0), "rpmL": round(self.rpm_f[0], 1),
            "rpmR": round(self.rpm_f[1], 1), "kp": 0.0, "dt": CONTROL_MS / 1000,
            "uP": round((lp[0].uP + lp[1].uP) / 2, 1), "uI": round((lp[0].integ + lp[1].integ) / 2, 1), "uD": 0.0,
            "rr": round(self.v, 2), "acc": round(self.accel, 1), "ym": round(sum(self.meas) / 2, 2),
            "uF": round((lp[0].uF + lp[1].uF) / 2, 1),
            "x": round(self.x * CM_PER_TURN, 2), "xr": round(self.x_ref * CM_PER_TURN, 2), "vr": round(self.v_ref, 1),
            "psi": round(self.psi, 1), "psir": round(self.psi_ref, 1), "wz": round(p["yaw_sign"] * yaw_true, 1),
            "dl": round(self.turn, 1),
            "le": round(self.line_last, 1), "lb": self.line_bits, "la": self.line_mode if act else 0,
            "st": "ACTIVE" if act else ("ESTOP" if (estop or self.fault) else "IDLE"),
        }
        return frame, fell
