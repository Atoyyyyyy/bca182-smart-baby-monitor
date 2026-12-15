"""Unit tests for alert/debounce logic and audio reassembly (run: docker compose run --rm api pytest -q)."""
import numpy as np

from app.alerts import AlertConfig, AlertEngine
from app.audio import Reassembler, pack_chunk


def cfg(**kw):
    c = AlertConfig()
    for k, v in kw.items():
        setattr(c, k, v)
    return c


# ---------------------------------------------------------------- cry confirmation
def test_single_positive_window_does_not_alert():
    e = AlertEngine(cfg())
    assert e.on_cry_window(0.95, 0.0) == []


def test_two_of_three_positive_windows_alert_once():
    e = AlertEngine(cfg())
    assert e.on_cry_window(0.9, 0.0) == []
    assert e.on_cry_window(0.2, 1.0) == []
    out = e.on_cry_window(0.8, 2.0)
    assert [a.type for a in out] == ["CRY"]
    assert out[0].prob == 0.9


def test_positives_too_far_apart_do_not_confirm():
    e = AlertEngine(cfg(confirm_window_s=5))
    e.on_cry_window(0.9, 0.0)
    assert e.on_cry_window(0.9, 20.0) == []


def test_cooldown_suppresses_repeat_until_ack():
    e = AlertEngine(cfg(cry_cooldown_s=60))
    e.on_cry_window(0.9, 0.0)
    assert e.on_cry_window(0.9, 1.0)              # first alert
    e.on_cry_window(0.9, 10.0)
    assert e.on_cry_window(0.9, 11.0) == []       # still crying, not acked -> suppressed
    e.on_cry_ack()
    e.on_cry_window(0.9, 20.0)
    assert e.on_cry_window(0.9, 21.0)             # acked -> new episode may alert


def test_cooldown_expires():
    e = AlertEngine(cfg(cry_cooldown_s=30))
    e.on_cry_window(0.9, 0.0)
    assert e.on_cry_window(0.9, 1.0)
    e.on_cry_window(0.9, 40.0)
    assert e.on_cry_window(0.9, 41.0)


def test_below_threshold_never_alerts():
    e = AlertEngine(cfg(cry_threshold=0.7))
    assert all(e.on_cry_window(0.69, float(t)) == [] for t in range(10))


# ---------------------------------------------------------------- environment
def test_temperature_hysteresis_no_flapping():
    e = AlertEngine(cfg(temp_high_c=28, hysteresis=1.0))
    assert [a.type for a in e.on_telemetry(28.5, 50, 0)] == ["TEMP_HIGH"]
    assert e.on_telemetry(27.8, 50, 5) == []      # inside band but within hysteresis -> stays active
    assert e.on_telemetry(28.4, 50, 10) == []     # no duplicate alert
    assert [a.type for a in e.on_telemetry(26.9, 50, 15)] == ["ENV_CLEAR"]


def test_environment_reminder_after_repeat_interval():
    e = AlertEngine(cfg(rh_high=70, env_repeat_s=300))
    assert e.on_telemetry(25, 75, 0)
    assert e.on_telemetry(25, 76, 100) == []
    assert [a.type for a in e.on_telemetry(25, 76, 301)] == ["RH_HIGH"]


def test_missing_values_are_ignored():
    e = AlertEngine(cfg())
    assert e.on_telemetry(None, None, 0) == []


# ---------------------------------------------------------------- liveness
def test_offline_then_online():
    e = AlertEngine(cfg(offline_after_s=30))
    e.mark_seen(0)
    assert e.check_offline(10) == []
    assert [a.type for a in e.check_offline(31)] == ["DEVICE_OFFLINE"]
    assert e.check_offline(60) == []              # only once
    assert [a.type for a in e.mark_seen(61)] == ["DEVICE_ONLINE"]


# ---------------------------------------------------------------- audio reassembly
def test_reassembly_out_of_order_and_privacy():
    r = Reassembler()
    pcm = (np.arange(1600, dtype="<i2")).tobytes()
    chunks = [pcm[i:i + 1000] for i in range(0, len(pcm), 1000)]
    n = len(chunks)
    for idx in reversed(range(1, n)):
        assert r.add("spark01", pack_chunk(7, idx, n, 16000, 123, chunks[idx])) is None
    win_id, sr, cap, x = r.add("spark01", pack_chunk(7, 0, n, 16000, 123, chunks[0]))
    assert (win_id, sr, cap) == (7, 16000, 123)
    assert len(x) == 1600 and abs(x[1] - 1 / 32768) < 1e-9
    assert r._p == {}                              # nothing retained after completion


def test_reassembly_rejects_garbage():
    r = Reassembler()
    assert r.add("spark01", b"nope") is None
    assert r.add("spark01", b"XXXX" + bytes(40)) is None


def test_cry_positives_must_be_within_last_n_windows():
    # Regression (live test run 2): two positives separated by quiet windows are separate blips, not a cry episode.
    e = AlertEngine(cfg())
    assert e.on_cry_window(0.9, 0.0) == []
    for t in (1.0, 2.0, 3.0):
        assert e.on_cry_window(0.1, t) == []
    assert e.on_cry_window(0.9, 4.0) == []
    assert e.on_cry_window(0.9, 5.0)               # two in the last three -> alert
