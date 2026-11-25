"""Base de datos local (SQLite) del laboratorio.

Tablas (docs/hmi/PLAN.md §5):
- sessions:   una por conexión al robot (o por reinicio del robot).
- telemetry:  una fila por trama, columnas con los campos del protocolo.
- events:     comandos, respuestas, cambios de parámetros y logs del robot.
- param_sets: juegos de parámetros con nombre (se usa desde F2).
- captures:   ensayos del banco de motores (fw ≥ 0.6.0): tramos de PWM (o de RPM, fw ≥ 0.7.0)
              y muestras [t_us, pwmL, pwmR, cL, cR(, ref·10)] tal como las mide el robot.

Todas las funciones son síncronas y seguras entre hilos (un lock); el gateway las
llama con asyncio.to_thread para no frenar el event loop.
"""
from __future__ import annotations

import json
import sqlite3
import threading
import time
from datetime import datetime, timezone
from pathlib import Path

SCHEMA_VERSION = 1

# Campo del protocolo → columna. El orden es el de las inserciones.
TEL_FIELDS = [
    ("seq", "seq"), ("t", "t_ms"), ("ang", "ang"), ("ref", "ref"), ("w", "w"),
    ("pwm", "pwm"), ("pwmM", "pwm_m"), ("rpmL", "rpm_l"), ("rpmR", "rpm_r"),
    ("kp", "kp"), ("dt", "dt"), ("uP", "u_p"), ("uI", "u_i"), ("uD", "u_d"), ("st", "st"),
    # RpmCascade (fw ≥ 0.8.0)
    ("rr", "rr"), ("acc", "acc"), ("ym", "ym"), ("uF", "u_f"),
    # M4 (fw ≥ 0.9.0)
    ("x", "x_cm"), ("xr", "x_ref_cm"), ("vr", "v_ref"), ("psi", "psi"), ("psir", "psi_ref"), ("wz", "wz"),
    ("dl", "d_l"),
    # Seguidor de línea (fw ≥ 0.11.0)
    ("le", "line_e"), ("lb", "line_bits"), ("la", "line_mode"),
]

DDL = """
CREATE TABLE IF NOT EXISTS sessions (
    id          INTEGER PRIMARY KEY,
    started_at  TEXT NOT NULL,
    ended_at    TEXT,
    transport   TEXT NOT NULL,
    target      TEXT,
    fw          TEXT,
    proto       INTEGER,
    params_json TEXT,
    notes       TEXT
);
CREATE TABLE IF NOT EXISTS telemetry (
    session_id INTEGER NOT NULL REFERENCES sessions(id) ON DELETE CASCADE,
    host_ts REAL NOT NULL,
    seq INTEGER, t_ms INTEGER,
    ang REAL, ref REAL, w REAL, pwm REAL, pwm_m REAL, rpm_l REAL, rpm_r REAL,
    kp REAL, dt REAL, u_p REAL, u_i REAL, u_d REAL, st TEXT,
    rr REAL, acc REAL, ym REAL, u_f REAL,
    x_cm REAL, x_ref_cm REAL, v_ref REAL, psi REAL, psi_ref REAL, wz REAL, d_l REAL,
    line_e REAL, line_bits REAL, line_mode REAL
);
CREATE INDEX IF NOT EXISTS telemetry_session_t ON telemetry(session_id, t_ms);
CREATE TABLE IF NOT EXISTS events (
    id         INTEGER PRIMARY KEY,
    session_id INTEGER REFERENCES sessions(id) ON DELETE CASCADE,
    host_ts    REAL NOT NULL,
    t_ms       INTEGER,
    kind       TEXT NOT NULL,
    payload    TEXT
);
CREATE INDEX IF NOT EXISTS events_session ON events(session_id, host_ts);
CREATE TABLE IF NOT EXISTS param_sets (
    id          INTEGER PRIMARY KEY,
    name        TEXT NOT NULL UNIQUE,
    created_at  TEXT NOT NULL,
    notes       TEXT,
    fw          TEXT,
    params_json TEXT NOT NULL
);
CREATE TABLE IF NOT EXISTS captures (
    id          INTEGER PRIMARY KEY,
    session_id  INTEGER REFERENCES sessions(id) ON DELETE SET NULL,
    created_at  TEXT NOT NULL,
    fw          TEXT,
    cap_id      INTEGER,
    state       TEXT,
    motor       TEXT,
    period_ms   INTEGER,
    seq_json    TEXT,
    enc_json    TEXT,
    n           INTEGER,
    rows_json   TEXT NOT NULL,
    notes       TEXT,
    kind        TEXT,
    cfg_json    TEXT
);
CREATE INDEX IF NOT EXISTS captures_session ON captures(session_id);
"""


def now_iso() -> str:
    return datetime.now(timezone.utc).isoformat(timespec="seconds")


class Database:
    def __init__(self, path: Path | str):
        self.path = Path(path)
        if str(path) != ":memory:":
            self.path.parent.mkdir(parents=True, exist_ok=True)
        self._lock = threading.Lock()
        self._con = sqlite3.connect(str(path), check_same_thread=False)
        self._con.row_factory = sqlite3.Row
        with self._lock:
            self._con.execute("PRAGMA journal_mode=WAL")
            self._con.execute("PRAGMA foreign_keys=ON")
            version = self._con.execute("PRAGMA user_version").fetchone()[0]
            if version > SCHEMA_VERSION:
                raise RuntimeError(f"la base {path} es de una versión más nueva ({version})")
            self._con.executescript(DDL)
            # Columnas agregadas después de crear la tabla (bases de versiones anteriores)
            cols = {r[1] for r in self._con.execute("PRAGMA table_info(captures)")}
            for col in ("kind", "cfg_json"):
                if col not in cols:
                    self._con.execute(f"ALTER TABLE captures ADD COLUMN {col} TEXT")
            cols = {r[1] for r in self._con.execute("PRAGMA table_info(telemetry)")}
            for col in ("rr", "acc", "ym", "u_f", "x_cm", "x_ref_cm", "v_ref", "psi", "psi_ref", "wz", "d_l",
                        "line_e", "line_bits", "line_mode"):
                if col not in cols:
                    self._con.execute(f"ALTER TABLE telemetry ADD COLUMN {col} REAL")
            self._con.execute(f"PRAGMA user_version={SCHEMA_VERSION}")
            self._con.commit()

    def close(self):
        with self._lock:
            self._con.close()

    # ---------------------------------------------------------------- sesiones
    def create_session(self, transport: str, target: str, fw: str | None, proto: int | None,
                       params: dict | None) -> int:
        with self._lock:
            cur = self._con.execute(
                "INSERT INTO sessions(started_at, transport, target, fw, proto, params_json) VALUES (?,?,?,?,?,?)",
                (now_iso(), transport, target, fw, proto, json.dumps(params) if params else None),
            )
            self._con.commit()
            return cur.lastrowid

    def end_session(self, session_id: int):
        with self._lock:
            self._con.execute("UPDATE sessions SET ended_at=? WHERE id=? AND ended_at IS NULL",
                              (now_iso(), session_id))
            self._con.commit()

    _SESSION_SQL = """
        SELECT s.*,
               (SELECT COUNT(*)    FROM telemetry t WHERE t.session_id = s.id) AS frames,
               (SELECT MIN(t_ms)   FROM telemetry t WHERE t.session_id = s.id) AS t_first,
               (SELECT MAX(t_ms)   FROM telemetry t WHERE t.session_id = s.id) AS t_last,
               (SELECT COUNT(*)    FROM events e    WHERE e.session_id = s.id) AS n_events
        FROM sessions s"""

    def list_sessions(self, limit: int = 200, q: str | None = None, transport: str | None = None) -> list[dict]:
        """Sesiones, la más reciente primero. `q` busca en notas, destino y firmware."""
        where, args = [], []
        if q:
            where.append("(s.notes LIKE ? OR s.target LIKE ? OR s.fw LIKE ? OR CAST(s.id AS TEXT) = ?)")
            args += [f"%{q}%", f"%{q}%", f"%{q}%", q]
        if transport:
            where.append("s.transport = ?")
            args.append(transport)
        sql = self._SESSION_SQL + (" WHERE " + " AND ".join(where) if where else "") + " ORDER BY s.id DESC LIMIT ?"
        with self._lock:
            rows = self._con.execute(sql, (*args, limit)).fetchall()
        return [_session_dict(r) for r in rows]

    def get_session(self, session_id: int) -> dict | None:
        with self._lock:
            r = self._con.execute(self._SESSION_SQL + " WHERE s.id=?", (session_id,)).fetchone()
        return _session_dict(r) if r else None

    def update_session_notes(self, session_id: int, notes: str | None) -> bool:
        with self._lock:
            n = self._con.execute("UPDATE sessions SET notes=? WHERE id=?", (notes, session_id)).rowcount
            self._con.commit()
        return n > 0

    def delete_session(self, session_id: int) -> bool:
        """Borra la sesión con su telemetría y sus eventos (ON DELETE CASCADE)."""
        with self._lock:
            n = self._con.execute("DELETE FROM sessions WHERE id=?", (session_id,)).rowcount
            self._con.commit()
        return n > 0

    # ---------------------------------------------------------------- telemetría
    def insert_telemetry(self, session_id: int, frames: list[tuple[float, dict]]):
        """`frames`: lista de (host_ts, trama JSON). Los campos ausentes quedan NULL."""
        if not frames:
            return
        cols = ", ".join(c for _, c in TEL_FIELDS)
        marks = ", ".join("?" * (len(TEL_FIELDS) + 2))
        rows = [(session_id, ts, *(f.get(k) for k, _ in TEL_FIELDS)) for ts, f in frames]
        with self._lock:
            self._con.executemany(f"INSERT INTO telemetry(session_id, host_ts, {cols}) VALUES ({marks})", rows)
            self._con.commit()

    def get_telemetry_columns(self, session_id: int, max_points: int = 20_000) -> dict:
        """Telemetría en columnas (para gráficas). Si hay más de `max_points` tramas se toma
        1 de cada `step`, en orden."""
        cols = [c for _, c in TEL_FIELDS]
        with self._lock:
            total = self._con.execute("SELECT COUNT(*) FROM telemetry WHERE session_id=?", (session_id,)).fetchone()[0]
            step = max(1, -(-total // max(1, max_points)))
            rows = self._con.execute(
                f"""SELECT {", ".join(cols)} FROM (
                       SELECT *, ROW_NUMBER() OVER (ORDER BY rowid) AS rn FROM telemetry WHERE session_id=?)
                    WHERE (rn - 1) % ? = 0 ORDER BY rn""", (session_id, step)).fetchall()
        data = {c: [r[i] for r in rows] for i, c in enumerate(cols)}
        return {"total": total, "step": step, "columns": data}

    def iter_telemetry(self, session_id: int, page: int = 5000):
        """Todas las filas de una sesión, por páginas (para exportar sin cargar todo)."""
        last = -1
        while True:
            with self._lock:
                rows = self._con.execute(
                    "SELECT rowid AS rid, * FROM telemetry WHERE session_id=? AND rowid > ? ORDER BY rowid LIMIT ?",
                    (session_id, last, page)).fetchall()
            if not rows:
                return
            last = rows[-1]["rid"]
            yield from rows

    def get_telemetry(self, session_id: int, t_from: int | None = None, t_to: int | None = None,
                      limit: int = 100_000, offset: int = 0) -> list[dict]:
        q = "SELECT * FROM telemetry WHERE session_id=?"
        args: list = [session_id]
        if t_from is not None:
            q += " AND t_ms >= ?"
            args.append(t_from)
        if t_to is not None:
            q += " AND t_ms <= ?"
            args.append(t_to)
        q += " ORDER BY rowid LIMIT ? OFFSET ?"
        args += [limit, offset]
        with self._lock:
            return [dict(r) for r in self._con.execute(q, args).fetchall()]

    # ---------------------------------------------------------------- eventos
    def add_event(self, session_id: int | None, kind: str, payload=None, t_ms: int | None = None,
                  host_ts: float | None = None) -> int:
        with self._lock:
            cur = self._con.execute(
                "INSERT INTO events(session_id, host_ts, t_ms, kind, payload) VALUES (?,?,?,?,?)",
                (session_id, host_ts or time.time(), t_ms, kind,
                 None if payload is None else json.dumps(payload, ensure_ascii=False)),
            )
            self._con.commit()
            return cur.lastrowid

    def get_events(self, session_id: int, limit: int = 10_000) -> list[dict]:
        with self._lock:
            rows = self._con.execute(
                "SELECT * FROM events WHERE session_id=? ORDER BY id LIMIT ?", (session_id, limit)).fetchall()
        out = []
        for r in rows:
            d = dict(r)
            d["payload"] = json.loads(d["payload"]) if d["payload"] else None
            out.append(d)
        return out

    # ---------------------------------------------------------------- ensayos del banco
    def add_capture(self, session_id: int | None, fw: str | None, meta: dict, enc: dict | None,
                    rows: list[list[int]]) -> int:
        """`meta`: el objeto `cap` del estado del banco (id, st, motor, period_ms, seq)."""
        with self._lock:
            cur = self._con.execute(
                "INSERT INTO captures(session_id, created_at, fw, cap_id, state, motor, period_ms, seq_json, enc_json,"
                " n, rows_json, kind, cfg_json) VALUES (?,?,?,?,?,?,?,?,?,?,?,?,?)",
                (session_id, now_iso(), fw, meta.get("id"), meta.get("st"), meta.get("motor"), meta.get("period_ms"),
                 json.dumps(meta.get("seq")), json.dumps(enc) if enc else None, len(rows), json.dumps(rows),
                 meta.get("kind", "pwm"), json.dumps(meta["rpmcfg"]) if meta.get("rpmcfg") else None),
            )
            self._con.commit()
            return cur.lastrowid

    def list_captures(self, session_id: int | None = None, limit: int = 200) -> list[dict]:
        sql = f"SELECT {_CAPTURE_META} FROM captures"
        args: tuple = ()
        if session_id is not None:
            sql += " WHERE session_id=?"
            args = (session_id,)
        with self._lock:
            rows = self._con.execute(sql + " ORDER BY id DESC LIMIT ?", (*args, limit)).fetchall()
        return [_capture_dict(r) for r in rows]

    def get_capture(self, capture_id: int) -> dict | None:
        with self._lock:
            r = self._con.execute("SELECT * FROM captures WHERE id=?", (capture_id,)).fetchone()
        return _capture_dict(r) if r else None

    def update_capture_notes(self, capture_id: int, notes: str | None) -> bool:
        with self._lock:
            n = self._con.execute("UPDATE captures SET notes=? WHERE id=?", (notes, capture_id)).rowcount
            self._con.commit()
        return n > 0

    def delete_capture(self, capture_id: int) -> bool:
        with self._lock:
            n = self._con.execute("DELETE FROM captures WHERE id=?", (capture_id,)).rowcount
            self._con.commit()
        return n > 0

    # ---------------------------------------------------------------- juegos de parámetros
    def list_param_sets(self) -> list[dict]:
        with self._lock:
            rows = self._con.execute("SELECT * FROM param_sets ORDER BY name COLLATE NOCASE").fetchall()
        return [_param_set_dict(r) for r in rows]

    def get_param_set(self, set_id: int) -> dict | None:
        with self._lock:
            r = self._con.execute("SELECT * FROM param_sets WHERE id=?", (set_id,)).fetchone()
        return _param_set_dict(r) if r else None

    def save_param_set(self, name: str, params: dict, notes: str | None = None, fw: str | None = None,
                       overwrite: bool = False) -> dict:
        """Crea un juego. Con el mismo nombre falla (ValueError) salvo `overwrite`, que lo
        reemplaza conservando su id."""
        with self._lock:
            row = self._con.execute("SELECT id FROM param_sets WHERE name=?", (name,)).fetchone()
            if row and not overwrite:
                raise ValueError(f"ya existe un juego llamado «{name}»")
            data = (now_iso(), notes, fw, json.dumps(params, ensure_ascii=False))
            if row:
                self._con.execute("UPDATE param_sets SET created_at=?, notes=?, fw=?, params_json=? WHERE id=?",
                                  (*data, row["id"]))
                set_id = row["id"]
            else:
                set_id = self._con.execute(
                    "INSERT INTO param_sets(name, created_at, notes, fw, params_json) VALUES (?,?,?,?,?)",
                    (name, *data)).lastrowid
            self._con.commit()
        return self.get_param_set(set_id)

    def delete_param_set(self, set_id: int) -> bool:
        with self._lock:
            n = self._con.execute("DELETE FROM param_sets WHERE id=?", (set_id,)).rowcount
            self._con.commit()
        return n > 0


# Columnas de un ensayo sin las muestras (para listarlos)
_CAPTURE_META = ("id, session_id, created_at, fw, cap_id, state, motor, period_ms, seq_json, enc_json, n, notes, "
                 "kind, cfg_json")


def _capture_dict(r: sqlite3.Row) -> dict:
    d = dict(r)
    d["seq"] = json.loads(d.pop("seq_json")) if d.get("seq_json") else None
    d["enc"] = json.loads(d.pop("enc_json")) if d.get("enc_json") else None
    d["cfg"] = json.loads(d.pop("cfg_json")) if d.get("cfg_json") else None
    d["kind"] = d.get("kind") or "pwm"
    if "rows_json" in d:
        d["rows"] = json.loads(d.pop("rows_json"))
    return d


def _param_set_dict(r: sqlite3.Row) -> dict:
    d = dict(r)
    d["params"] = json.loads(d.pop("params_json"))
    return d


def _session_dict(r: sqlite3.Row) -> dict:
    d = dict(r)
    d["params"] = json.loads(d.pop("params_json")) if d.get("params_json") else None
    return d
