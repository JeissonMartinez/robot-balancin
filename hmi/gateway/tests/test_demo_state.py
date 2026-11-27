"""StateFeedback en el robot simulado: la ley de src/state_feedback.cpp sobre el modelo del diseño."""
import json
import math
import random
from pathlib import Path

from app.transports.demo_state import SimState

SCHEMA = json.loads((Path(__file__).parent.parent / "app/transports/demo_schema.json").read_text(encoding="utf-8"))
DEFAULTS = {d["key"]: d["def"] for d in SCHEMA}


def run(params, seconds, sim=None, seed=1, script=None):
    random.seed(seed)
    sim = sim or SimState()
    frames, falls = [], 0
    for n in range(int(seconds / 0.02)):
        if script:
            script(sim, n * 0.02)
        f, fell = sim.step(params, estop=False)
        falls += fell
        frames.append(f)
    return frames, falls


def test_factory_structure_is_state_feedback():
    assert DEFAULTS["structure"] == "StateFeedback"


def test_holds_with_factory_params():
    frames, falls = run(DEFAULTS, 30)
    assert falls == 0
    assert max(abs(f["ang"]) for f in frames[100:]) < 2
    assert abs(frames[-1]["x"]) < 5


def test_session64_gains_fall():
    """Kθ por debajo del mínimo (a + kx)/b: con los encoders midiendo, el robot se cae."""
    _, falls = run({**DEFAULTS, "sf_k_theta": 7.8, "sf_k_omega": 8.8, "sf_k_v": 1.08, "sf_k_x": 140.3}, 15)
    assert falls > 0


def test_drives_forward_without_running_away():
    def script(sim, t):
        if 3 <= t < 13:
            sim.drive(20, 0)

    frames, falls = run({**DEFAULTS, "v_ref_max": 40}, 22, script=script)
    assert falls == 0
    cruise = [f for i, f in enumerate(frames) if 8 <= i * 0.02 < 12]
    rpm = sum((f["rpmL"] + f["rpmR"]) / 2 for f in cruise) / len(cruise)
    assert 18 < rpm < 23, rpm
    assert max(abs(f["rr"]) for f in frames) < 40          # lejos del tope
    assert abs(frames[-1]["x"] - frames[-1]["xr"]) < 3     # se detiene donde debe
    assert abs(frames[-1]["rr"]) < 5


def test_turns_at_the_requested_rate():
    def script(sim, t):
        if 3 <= t < 9:
            sim.drive(0, 30)

    frames, falls = run(DEFAULTS, 16, script=script)
    assert falls == 0
    mid = [f["wz"] for i, f in enumerate(frames) if 5 <= i * 0.02 < 8]
    assert 27 < sum(mid) / len(mid) < 33
    assert abs(frames[-1]["psi"] - frames[-1]["psir"]) < 3
    assert abs(frames[-1]["x"]) < 5                        # gira sobre su sitio


def test_trim_brings_it_back_when_theta0_is_wrong():
    frames, falls = run(DEFAULTS, 40, sim=SimState(theta0_error=1.5))
    assert falls == 0
    assert abs(frames[-1]["x"]) < 4
    assert abs(frames[-1]["ref"] - 1.5) < 0.3              # θ0 corregido ≈ el error real
    without, _ = run({**DEFAULTS, "sf_k_trim": 0}, 40, sim=SimState(theta0_error=1.5))
    assert abs(without[-1]["x"]) > 10


def test_recovers_from_a_push():
    def script(sim, t):
        if abs(t - 5) < 0.011:
            sim.om += math.radians(40)

    frames, falls = run(DEFAULTS, 12, script=script)
    assert falls == 0 and abs(frames[-1]["x"]) < 5


def test_dead_encoders_stop_the_robot():
    sim = SimState()
    sim.encoders_ok = False
    frames, _ = run(DEFAULTS, 5, sim=sim)
    assert frames[-1]["st"] == "ESTOP"
    assert next(i for i, f in enumerate(frames) if f["st"] == "ESTOP") * 0.02 < 2.5


def test_no_false_encoder_fault_while_driving():
    def script(sim, t):
        if 5 <= t < 15:
            sim.drive(20, 0)
        if 20 <= t < 26:
            sim.drive(0, 30)

    frames, falls = run({**DEFAULTS, "v_ref_max": 40}, 40, script=script)
    assert falls == 0 and all(f["st"] == "ACTIVE" for f in frames[10:])


# ------------------------------------------------------------ seguidor de línea (M6)
def _auto_run(params, seconds, seed=1):
    random.seed(seed)
    sim = SimState()
    frames, falls, err = [], 0, "sin intentar"
    for n in range(int(seconds / 0.02)):
        if n == 150:
            err = sim.set_auto(True)
        f, fell = sim.step(params, estop=False)
        falls += fell
        frames.append(f)
    return sim, frames, falls, err


def test_auto_follows_the_line_at_cruise_speed():
    p = {**DEFAULTS, "v_ref_max": 40, "v_accel": 100, "r_ref_max": 50}
    sim, frames, falls, err = _auto_run(p, 60)
    assert err is None and falls == 0
    late = frames[500:]
    assert all(f["la"] == 1 for f in late), {f["la"] for f in late}      # nunca perdió la línea
    assert max(abs(f["le"]) for f in late) < 32                             # en curva queda corrida r/Kp, sin salirse
    rpm = sum((f["rpmL"] + f["rpmR"]) / 2 for f in late) / len(late)
    assert 27 < rpm < 33, rpm
    assert frames[-1]["x"] > 400                                          # recorrió varias curvas


def test_auto_without_gain_loses_the_line_and_stops():
    p = {**DEFAULTS, "v_ref_max": 40, "v_accel": 100, "lf_kp": 0, "lf_kd": 0}
    sim, frames, falls, _ = _auto_run(p, 40)
    assert falls == 0
    assert frames[-1]["la"] == 3 and abs(frames[-1]["rr"]) < 3            # detenido en su sitio


def test_auto_needs_the_robot_controlling_and_manual_drive_cancels_it():
    sim = SimState()
    assert sim.set_auto(True) is not None                                 # todavía no controla
    for _ in range(150):
        sim.step(DEFAULTS, estop=False)
    assert sim.set_auto(True) is None
    sim.step(DEFAULTS, estop=True)
    assert sim.auto is False                                              # la parada lo apaga


# ------------------------------------------------------------ batería (fw 0.12.0)
def test_3s_battery_raises_the_rpm_ceiling_and_still_balances():
    from app.transports.demo_state import rpm_limit
    p2 = {**DEFAULTS, "rpm_ref_max": 100, "v_ref_max": 80, "v_accel": 100}
    p3 = {**p2, "bat_cells": 3}
    assert 48 < rpm_limit(p2) < 53 and 74 < rpm_limit(p3) < 80
    # el crucero necesita margen bajo el techo: 30 de 50 en 2S y 60 de 76 en 3S (a 40 en 2S, se cae)
    for p, cells, v in ((p2, 2, 30), (p3, 3, 60)):
        sim = SimState()
        sim.battery_cells = cells

        def script(s, t, v=v):
            if 3 <= t < 12:
                s.drive(v, 0)

        frames, falls = run(p, 20, sim=sim, script=script)
        assert falls == 0
        cruise = [(f["rpmL"] + f["rpmR"]) / 2 for i, f in enumerate(frames) if 8 <= i * 0.02 < 11]
        assert abs(sum(cruise) / len(cruise) - v) < 3


def test_wrong_battery_setting_still_balances():
    """Decirle 2S con una 3S puesta (o al revés) cambia la ganancia del lazo de RPM, pero no tumba al robot."""
    for told, real in ((2, 3), (3, 2)):
        sim = SimState()
        sim.battery_cells = real
        frames, falls = run({**DEFAULTS, "bat_cells": told}, 20, sim=sim)
        assert falls == 0 and max(abs(f["ang"]) for f in frames[100:]) < 3
