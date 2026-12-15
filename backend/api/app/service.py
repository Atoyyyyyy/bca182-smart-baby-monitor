"""Backend service: MQTT ingest -> SQLite, cry inference, alert engine, live push to clients."""
from __future__ import annotations

import asyncio
import json
import logging
import os
import threading
import time
from concurrent.futures import ThreadPoolExecutor
from typing import Any, Dict, List, Optional, Set

import paho.mqtt.client as mqtt

from .alerts import Alert, AlertConfig, AlertEngine
from .audio import CryClassifier, Reassembler
from .db import DB, now_ms

log = logging.getLogger("service")


class Hub:
    """Fan-out of JSON messages to WebSocket clients (thread-safe producers)."""

    def __init__(self):
        self.loop: Optional[asyncio.AbstractEventLoop] = None
        self.clients: Set[asyncio.Queue] = set()

    def publish(self, msg: Dict[str, Any]) -> None:
        if not self.loop:
            return
        for q in list(self.clients):
            self.loop.call_soon_threadsafe(q.put_nowait, msg)


class Service:
    def __init__(self):
        self.device = os.getenv("DEVICE_ID", "spark01")
        self.db = DB(os.getenv("DB_PATH", "babymon.sqlite3"))
        self.cfg = AlertConfig()
        self.engine = AlertEngine(self.cfg)
        self.reasm = Reassembler()
        self.clf = CryClassifier(os.getenv("MODEL_PATH", "/models/cry_model.joblib"))
        if self.clf.ready:
            self.cfg.cry_threshold = self.clf.threshold
        self.hub = Hub()
        self.pool = ThreadPoolExecutor(max_workers=1, thread_name_prefix="infer")
        self.mqtt_connected = False
        self.cry: Dict[str, Any] = {"state": "unknown", "prob": None, "ts_ms": None, "event_id": None}
        self.stats = {"windows": 0, "inference_ms_last": None, "audio_dropped": 0}
        self._lock = threading.Lock()
        # Persistent session (clean_session=False): while the backend is disconnected, the broker keeps its
        # subscriptions and queues QoS 1 messages (device events, status) for it, also across a broker restart
        # (mosquitto persistence). Without it, a device that reconnects first and flushes its offline event
        # queue loses those events (seen in the M7 broker-outage test). QoS 0 audio/telemetry is never queued.
        self.m = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id="babymon-backend", clean_session=False)
        self.m.username_pw_set("backend", os.getenv("MQTT_BACKEND_PASSWORD", ""))
        self.m.on_connect = self._on_connect
        self.m.on_disconnect = self._on_disconnect
        self.m.on_message = self._on_message
        self.m.reconnect_delay_set(1, 4)

    # ------------------------------------------------------------------ lifecycle
    def start(self, loop: asyncio.AbstractEventLoop) -> None:
        self.hub.loop = loop
        self.m.connect_async(os.getenv("MQTT_HOST", "localhost"), int(os.getenv("MQTT_PORT", "1883")), keepalive=30)
        self.m.loop_start()
        threading.Thread(target=self._watchdog, daemon=True, name="watchdog").start()

    def stop(self) -> None:
        self.m.loop_stop()
        self.pool.shutdown(wait=False)

    def _watchdog(self) -> None:
        while True:
            time.sleep(2)
            for a in self.engine.check_offline(time.time()):
                self._emit(a)
                self._push_status()

    # ------------------------------------------------------------------ MQTT
    def _on_connect(self, c, userdata, flags, reason, props=None):
        self.mqtt_connected = not reason.is_failure
        log.info("mqtt connected: %s", reason)
        c.subscribe("babymon/+/telemetry", qos=0)
        c.subscribe("babymon/+/heartbeat", qos=0)
        c.subscribe("babymon/+/status", qos=1)
        c.subscribe("babymon/+/event", qos=1)
        c.subscribe("babymon/+/audio", qos=0)

    def _on_disconnect(self, c, userdata, flags, reason, props=None):
        self.mqtt_connected = False
        log.warning("mqtt disconnected: %s", reason)

    def _on_message(self, c, userdata, msg: mqtt.MQTTMessage):
        try:
            _, device, kind = msg.topic.split("/", 2)
        except ValueError:
            return
        if device != self.device:
            return
        try:
            if kind == "audio":
                self._on_audio(device, msg.payload)
                return
            text = msg.payload.decode("utf-8", "replace")
            if kind == "status":
                self._on_status(device, text.strip())
                return
            data = json.loads(text) if text.startswith("{") else {}
            if kind == "telemetry":
                self._on_telemetry(device, data)
            elif kind == "heartbeat":
                self._on_heartbeat(device, data)
            elif kind == "event":
                self._on_device_event(device, data)
        except Exception:  # never let one bad message kill the MQTT thread
            log.exception("bad message on %s", msg.topic)

    def publish_cmd(self, payload: Dict[str, Any]) -> None:
        self.m.publish(f"babymon/{self.device}/cmd", json.dumps(payload, separators=(",", ":")), qos=1)

    # ------------------------------------------------------------------ handlers
    @staticmethod
    def _ts(data: Dict[str, Any]) -> int:
        ts = data.get("ts") or 0
        return int(ts) if ts and ts > 1_600_000_000_000 else now_ms()

    def _on_status(self, device: str, text: str) -> None:
        online = text.startswith("online")
        st = self.db.status(device)
        self.db.set_status(device, online, (st or {}).get("status", {}) | {"link": text})
        if online:
            for a in self.engine.mark_seen(time.time()):
                self._emit(a)
        self._push_status()

    def _on_heartbeat(self, device: str, d: Dict[str, Any]) -> None:
        for a in self.engine.mark_seen(time.time()):
            self._emit(a)
        self.db.set_status(device, True, d)
        self._push_status()

    def _on_telemetry(self, device: str, d: Dict[str, Any]) -> None:
        row = self.db.add_reading(device, self._ts(d), d)
        self.hub.publish({"type": "reading", "reading": row})
        if d.get("rules") == 1:
            # The real device evaluates env/safety rules itself (works offline, drives the local alarm)
            # and reports them as events, so the backend only tracks liveness here (no duplicate alerts).
            for a in self.engine.mark_seen(time.time()):
                self._emit(a)
            return
        for a in self.engine.on_telemetry(d.get("t_c", d.get("t")), d.get("rh"), time.time()):
            self._emit(a)

    def _on_device_event(self, device: str, d: Dict[str, Any]) -> None:
        etype = str(d.get("type", "device")).upper()
        if etype == "ACK":
            target = d.get("event_id")
            if not target:
                open_cry = [e for e in self.db.unacked_alerts(device) if e["type"] == "CRY"]
                target = open_cry[0]["id"] if open_cry else None
            if target:
                self.ack(int(target), by="device-button", notify_device=False)
            return
        sev = d.get("severity") or ("alert" if etype in ("FAULT", "LOUD_SOUND") else "warning")
        if d.get("active") == 0:            # device reports a condition returning to normal
            etype, sev = "CLEARED", "info"
        if sev not in ("alert", "warning", "info"):
            sev = "alert"
        ev = self.db.add_event(device, self._ts(d), etype, sev, d.get("detail", ""), None, "device")
        self.hub.publish({"type": "event", "event": ev})

    def _on_audio(self, device: str, payload: bytes) -> None:
        rx = now_ms()
        done = self.reasm.add(device, payload)
        self.stats["audio_dropped"] = self.reasm.dropped
        if done:
            win_id, sr, cap, x = done
            self.pool.submit(self._infer, device, win_id, sr, cap, x, rx)

    def _infer(self, device: str, win_id: int, sr: int, cap_ms: int, x, rx_ms: int) -> None:
        if not self.clf.ready and not self.clf.load():
            return
        if self.clf.ready:
            self.cfg.cry_threshold = self.clf.threshold
        t0 = time.perf_counter()
        prob = self.clf.predict(x, sr)
        del x                                           # audio discarded right after inference
        done = now_ms()
        self.stats["windows"] += 1
        self.stats["inference_ms_last"] = round((time.perf_counter() - t0) * 1000, 1)
        label = "cry" if prob >= self.cfg.cry_threshold else "non_cry"
        src = "device" if win_id < 0x80000000 else "audionode"
        self.db.add_inference(device, win_id, cap_ms or rx_ms, rx_ms, done, prob, label, src)
        with self._lock:
            self.cry.update(state="possible_cry" if label == "cry" else "quiet", prob=round(prob, 3), ts_ms=done)
        self.hub.publish({"type": "inference", "win_id": win_id, "prob": round(prob, 3), "label": label,
                          "capture_ms": cap_ms, "done_ms": done})
        for a in self.engine.on_cry_window(prob, (cap_ms or rx_ms) / 1000.0):
            self._emit(a, capture_ms=cap_ms or rx_ms)

    # ------------------------------------------------------------------ events
    def _emit(self, a: Alert, capture_ms: Optional[int] = None) -> Dict[str, Any]:
        ev = self.db.add_event(self.device, int(a.ts * 1000), a.type, a.severity, a.detail, a.prob, "backend", capture_ms)
        if a.type == "CRY":
            with self._lock:
                self.cry.update(state="crying", event_id=ev["id"], prob=a.prob, ts_ms=ev["ts_ms"])
            self.publish_cmd({"type": "cry", "state": 1, "prob": round(a.prob or 0, 3), "event_id": ev["id"]})
        log.info("EVENT %s %s %s", ev["id"], a.type, a.detail)
        self.hub.publish({"type": "event", "event": ev})
        return ev

    def ack(self, event_id: int, by: str, notify_device: bool = True) -> Optional[Dict[str, Any]]:
        ev = self.db.ack_event(event_id, by)
        if not ev:
            return None
        if ev["type"] == "CRY":
            self.engine.on_cry_ack()
            with self._lock:
                if self.cry.get("event_id") == event_id:
                    self.cry.update(state="acknowledged")
        if notify_device:
            self.publish_cmd({"type": "ack", "event_id": event_id})
        self.hub.publish({"type": "ack", "event": ev})
        return ev

    # ------------------------------------------------------------------ views
    def _push_status(self) -> None:
        self.hub.publish({"type": "status", "status": self.latest()})

    def latest(self) -> Dict[str, Any]:
        now = now_ms()
        r = self.db.latest_reading(self.device)
        st = self.db.status(self.device) or {}
        last_rx = r["rx_ms"] if r else None
        return {
            "device": self.device,
            "server_time_ms": now,
            "online": bool(st.get("online")) and not self.engine.offline,
            "last_seen_ms": st.get("last_seen_ms"),
            "last_reading_ms": last_rx,
            "stale": (last_rx is None) or (now - last_rx > self.cfg.offline_after_s * 1000),
            "reading": r,
            "device_status": st.get("status", {}),
            "cry": dict(self.cry, model_ready=self.clf.ready, threshold=self.cfg.cry_threshold),
            "unacked": self.db.unacked_alerts(self.device),
            "backend": {"mqtt_connected": self.mqtt_connected, **self.stats},
        }
