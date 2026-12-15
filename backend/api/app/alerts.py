"""Alert engine: pure, deterministic rules (unit-tested in tests/test_alerts.py).

Rules (documented in docs/PRD.md section 5):
* Cry: a window is "positive" when p(cry) >= threshold. A CRY event is raised when at least
  `confirm_k` of the last `confirm_n` windows (received within `confirm_window_s`) are positive.
  After a CRY event, further CRY events are suppressed for `cry_cooldown_s` unless the previous
  one was acknowledged (then a new confirmed episode may alert again immediately).
* Environment: temperature / humidity outside [low, high] raises an alarm once; it clears only
  after the value returns inside the band by `hysteresis` (prevents flapping). While still
  active, a reminder is re-raised every `env_repeat_s`.
* Device offline: no telemetry for `offline_after_s` -> DEVICE_OFFLINE (once), back -> DEVICE_ONLINE.
"""
from __future__ import annotations

from collections import deque
from dataclasses import dataclass, field
from typing import Deque, Dict, List, Optional


@dataclass
class AlertConfig:
    cry_threshold: float = 0.70
    confirm_k: int = 2
    confirm_n: int = 3
    confirm_window_s: float = 12.0
    cry_cooldown_s: float = 60.0
    temp_low_c: float = 20.0
    temp_high_c: float = 28.0
    rh_low: float = 30.0
    rh_high: float = 70.0
    hysteresis: float = 1.0
    env_repeat_s: float = 300.0
    offline_after_s: float = 30.0


@dataclass
class Alert:
    type: str           # CRY | TEMP_HIGH | TEMP_LOW | RH_HIGH | RH_LOW | ENV_CLEAR | DEVICE_OFFLINE | DEVICE_ONLINE
    severity: str       # alert | warning | info
    detail: str
    ts: float
    prob: Optional[float] = None


@dataclass
class _EnvState:
    active: bool = False
    last_raised: float = 0.0


class AlertEngine:
    def __init__(self, cfg: Optional[AlertConfig] = None):
        self.cfg = cfg or AlertConfig()
        self._windows: Deque[tuple] = deque(maxlen=self.cfg.confirm_n)
        self._last_cry_ts: Optional[float] = None
        self._last_cry_acked = True
        self._env: Dict[str, _EnvState] = {k: _EnvState() for k in ("TEMP_HIGH", "TEMP_LOW", "RH_HIGH", "RH_LOW")}
        self._last_seen: Optional[float] = None
        self._offline = False

    # ------------------------------------------------------------------ cry
    def on_cry_window(self, prob: float, ts: float) -> List[Alert]:
        c = self.cfg
        self._windows.append((ts, prob >= c.cry_threshold, prob))
        recent = [w for w in self._windows if ts - w[0] <= c.confirm_window_s]
        positives = [w for w in recent if w[1]]
        if len(positives) < c.confirm_k:
            return []
        in_cooldown = (
            self._last_cry_ts is not None
            and ts - self._last_cry_ts < c.cry_cooldown_s
            and not self._last_cry_acked
        )
        if in_cooldown:
            return []
        self._last_cry_ts = ts
        self._last_cry_acked = False
        self._windows.clear()  # a new episode needs fresh confirmation
        best = max(p for _, _, p in positives)
        return [Alert("CRY", "alert", f"Possible baby crying ({len(positives)}/{c.confirm_n} windows)", ts, best)]

    def on_cry_ack(self) -> None:
        self._last_cry_acked = True
        self._windows.clear()  # windows heard before the ack must not confirm a new episode

    # ---------------------------------------------------------- environment
    def _band(self, key: str, value: float, ts: float, breached: bool, cleared: bool, text: str) -> List[Alert]:
        st = self._env[key]
        if breached and not st.active:
            st.active, st.last_raised = True, ts
            return [Alert(key, "warning", text, ts)]
        if breached and st.active and ts - st.last_raised >= self.cfg.env_repeat_s:
            st.last_raised = ts
            return [Alert(key, "warning", text + " (still)", ts)]
        if st.active and cleared:
            st.active = False
            return [Alert("ENV_CLEAR", "info", f"{key} cleared ({value:.1f})", ts)]
        return []

    def on_telemetry(self, t_c: Optional[float], rh: Optional[float], ts: float) -> List[Alert]:
        c, out = self.cfg, []
        out += self.mark_seen(ts)
        if t_c is not None:
            out += self._band("TEMP_HIGH", t_c, ts, t_c > c.temp_high_c, t_c <= c.temp_high_c - c.hysteresis,
                              f"Room temperature high: {t_c:.1f} C (> {c.temp_high_c:.0f})")
            out += self._band("TEMP_LOW", t_c, ts, t_c < c.temp_low_c, t_c >= c.temp_low_c + c.hysteresis,
                              f"Room temperature low: {t_c:.1f} C (< {c.temp_low_c:.0f})")
        if rh is not None:
            out += self._band("RH_HIGH", rh, ts, rh > c.rh_high, rh <= c.rh_high - c.hysteresis,
                              f"Humidity high: {rh:.0f}% (> {c.rh_high:.0f})")
            out += self._band("RH_LOW", rh, ts, rh < c.rh_low, rh >= c.rh_low + c.hysteresis,
                              f"Humidity low: {rh:.0f}% (< {c.rh_low:.0f})")
        return out

    # ------------------------------------------------------------- liveness
    def mark_seen(self, ts: float) -> List[Alert]:
        self._last_seen = ts
        if self._offline:
            self._offline = False
            return [Alert("DEVICE_ONLINE", "info", "Device reconnected", ts)]
        return []

    def check_offline(self, now: float) -> List[Alert]:
        if self._last_seen is None or self._offline:
            return []
        if now - self._last_seen > self.cfg.offline_after_s:
            self._offline = True
            return [Alert("DEVICE_OFFLINE", "alert",
                          f"No data from device for {int(now - self._last_seen)} s (check Wi-Fi/power)", now)]
        return []

    @property
    def offline(self) -> bool:
        return self._offline
