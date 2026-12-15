"""SQLite persistence (thread-safe via a single lock; WAL mode)."""
from __future__ import annotations

import json
import sqlite3
import threading
import time
from typing import Any, Dict, List, Optional

SCHEMA = """
CREATE TABLE IF NOT EXISTS readings (
  id INTEGER PRIMARY KEY AUTOINCREMENT,
  device TEXT NOT NULL, ts_ms INTEGER NOT NULL, rx_ms INTEGER NOT NULL,
  t_c REAL, rh REAL, lux REAL, prox INTEGER, ax REAL, ay REAL, az REAL,
  tilt REAL, moved INTEGER, rssi INTEGER, heap INTEGER, uptime_s INTEGER, raw TEXT
);
CREATE INDEX IF NOT EXISTS ix_readings_ts ON readings(device, ts_ms);
CREATE TABLE IF NOT EXISTS events (
  id INTEGER PRIMARY KEY AUTOINCREMENT,
  device TEXT NOT NULL, ts_ms INTEGER NOT NULL, type TEXT NOT NULL, severity TEXT NOT NULL,
  detail TEXT, prob REAL, source TEXT,
  capture_ms INTEGER, notified_ms INTEGER, app_rx_ms INTEGER,
  ack_ms INTEGER, ack_by TEXT
);
CREATE INDEX IF NOT EXISTS ix_events_ts ON events(device, ts_ms);
CREATE TABLE IF NOT EXISTS inferences (
  id INTEGER PRIMARY KEY AUTOINCREMENT,
  device TEXT NOT NULL, win_id INTEGER, capture_ms INTEGER, rx_ms INTEGER, done_ms INTEGER,
  prob REAL, label TEXT, source TEXT
);
CREATE TABLE IF NOT EXISTS device_status (
  device TEXT PRIMARY KEY, online INTEGER, last_seen_ms INTEGER, status TEXT
);
"""


def now_ms() -> int:
    return int(time.time() * 1000)


class DB:
    def __init__(self, path: str):
        self._lock = threading.Lock()
        self._c = sqlite3.connect(path, check_same_thread=False)
        self._c.row_factory = sqlite3.Row
        with self._lock:
            self._c.execute("PRAGMA journal_mode=WAL")
            self._c.executescript(SCHEMA)
            self._c.commit()

    def _exec(self, sql: str, args: tuple = ()) -> sqlite3.Cursor:
        with self._lock:
            cur = self._c.execute(sql, args)
            self._c.commit()
            return cur

    def _rows(self, sql: str, args: tuple = ()) -> List[Dict[str, Any]]:
        with self._lock:
            return [dict(r) for r in self._c.execute(sql, args).fetchall()]

    # ---- readings
    def add_reading(self, device: str, ts_ms: int, d: Dict[str, Any]) -> Dict[str, Any]:
        def g(*keys):  # PRD field names first, short legacy names as fallback
            for k in keys:
                if d.get(k) is not None:
                    return d[k]
            return None

        row = dict(
            device=device, ts_ms=ts_ms, rx_ms=now_ms(),
            t_c=g("t_c", "t"), rh=g("rh"), lux=g("lux"), prox=g("prox"),
            ax=g("ax"), ay=g("ay"), az=g("az"), tilt=g("tilt_deg", "tilt"),
            moved=g("moved"), rssi=g("rssi"), heap=g("heap_free", "heap"), uptime_s=g("uptime_s", "up"),
            raw=json.dumps(d),
        )
        cols = ",".join(row)
        cur = self._exec(f"INSERT INTO readings ({cols}) VALUES ({','.join('?' * len(row))})", tuple(row.values()))
        row["id"] = cur.lastrowid
        return row

    def readings(self, device: str, since_ms: int = 0, limit: int = 500) -> List[Dict[str, Any]]:
        return self._rows(
            "SELECT id,device,ts_ms,rx_ms,t_c,rh,lux,prox,ax,ay,az,tilt,moved,rssi,heap,uptime_s FROM readings "
            "WHERE device=? AND ts_ms>=? ORDER BY ts_ms DESC LIMIT ?", (device, since_ms, limit))

    def latest_reading(self, device: str) -> Optional[Dict[str, Any]]:
        r = self.readings(device, 0, 1)
        return r[0] if r else None

    # ---- events
    def add_event(self, device: str, ts_ms: int, type_: str, severity: str, detail: str,
                  prob: Optional[float] = None, source: str = "backend", capture_ms: Optional[int] = None) -> Dict[str, Any]:
        cur = self._exec(
            "INSERT INTO events (device,ts_ms,type,severity,detail,prob,source,capture_ms,notified_ms) VALUES (?,?,?,?,?,?,?,?,?)",
            (device, ts_ms, type_, severity, detail, prob, source, capture_ms, now_ms()))
        return self.event(cur.lastrowid)

    def event(self, event_id: int) -> Optional[Dict[str, Any]]:
        r = self._rows("SELECT * FROM events WHERE id=?", (event_id,))
        return r[0] if r else None

    def events(self, device: str, type_: Optional[str] = None, q: Optional[str] = None,
               since_ms: int = 0, limit: int = 200) -> List[Dict[str, Any]]:
        sql, args = "SELECT * FROM events WHERE device=? AND ts_ms>=?", [device, since_ms]
        if type_:
            sql += " AND type=?"
            args.append(type_)
        if q:
            sql += " AND (detail LIKE ? OR type LIKE ?)"
            args += [f"%{q}%", f"%{q}%"]
        sql += " ORDER BY ts_ms DESC LIMIT ?"
        args.append(limit)
        return self._rows(sql, tuple(args))

    def ack_event(self, event_id: int, by: str) -> Optional[Dict[str, Any]]:
        self._exec("UPDATE events SET ack_ms=?, ack_by=? WHERE id=? AND ack_ms IS NULL", (now_ms(), by, event_id))
        return self.event(event_id)

    def mark_delivered(self, event_id: int, app_rx_ms: int) -> None:
        self._exec("UPDATE events SET app_rx_ms=? WHERE id=? AND app_rx_ms IS NULL", (app_rx_ms, event_id))

    def unacked_alerts(self, device: str) -> List[Dict[str, Any]]:
        return self._rows("SELECT * FROM events WHERE device=? AND ack_ms IS NULL AND severity IN ('alert','warning') "
                          "ORDER BY ts_ms DESC LIMIT 20", (device,))

    # ---- inferences (no audio is ever stored)
    def add_inference(self, device: str, win_id: int, capture_ms: int, rx_ms: int, done_ms: int,
                      prob: float, label: str, source: str) -> None:
        self._exec("INSERT INTO inferences (device,win_id,capture_ms,rx_ms,done_ms,prob,label,source) VALUES (?,?,?,?,?,?,?,?)",
                   (device, win_id, capture_ms, rx_ms, done_ms, prob, label, source))

    def inferences(self, device: str, since_ms: int = 0, limit: int = 200) -> List[Dict[str, Any]]:
        return self._rows("SELECT * FROM inferences WHERE device=? AND done_ms>=? ORDER BY id DESC LIMIT ?",
                          (device, since_ms, limit))

    def last_inference(self, device: str) -> Optional[Dict[str, Any]]:
        r = self._rows("SELECT * FROM inferences WHERE device=? ORDER BY id DESC LIMIT 1", (device,))
        return r[0] if r else None

    # ---- device status
    def set_status(self, device: str, online: bool, status: Dict[str, Any]) -> None:
        self._exec("INSERT INTO device_status (device,online,last_seen_ms,status) VALUES (?,?,?,?) "
                   "ON CONFLICT(device) DO UPDATE SET online=excluded.online,last_seen_ms=excluded.last_seen_ms,status=excluded.status",
                   (device, int(online), now_ms(), json.dumps(status)))

    def status(self, device: str) -> Optional[Dict[str, Any]]:
        r = self._rows("SELECT * FROM device_status WHERE device=?", (device,))
        if not r:
            return None
        r[0]["status"] = json.loads(r[0]["status"] or "{}")
        return r[0]
