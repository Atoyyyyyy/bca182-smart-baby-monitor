"""API auth and data-flow tests with an in-process service (MQTT broker not required)."""
import os
import tempfile

os.environ["API_TOKEN"] = "test-token"   # override any real token from .env
os.environ["DB_PATH"] = os.path.join(tempfile.mkdtemp(), "t.sqlite3")
os.environ["MQTT_HOST"] = "127.0.0.1"
os.environ["MQTT_PORT"] = "1"           # unreachable on purpose: API must still work

from fastapi.testclient import TestClient  # noqa: E402

from app import main  # noqa: E402

H = {"Authorization": "Bearer test-token"}


def test_auth_required():
    with TestClient(main.app) as c:
        assert c.get("/api/health").status_code == 200
        assert c.get("/api/latest").status_code == 401
        assert c.get("/api/latest", headers={"Authorization": "Bearer wrong"}).status_code == 401
        assert c.get("/api/latest", headers=H).status_code == 200


def test_telemetry_to_history_and_ack():
    with TestClient(main.app) as c:
        svc = main.svc
        svc._on_telemetry("spark01", {"t": 31.0, "rh": 50, "lux": 10})
        latest = c.get("/api/latest", headers=H).json()
        assert latest["reading"]["t_c"] == 31.0 and latest["stale"] is False
        evs = c.get("/api/events", headers=H, params={"type": "TEMP_HIGH"}).json()
        assert evs and evs[0]["type"] == "TEMP_HIGH"
        ev = c.post(f"/api/events/{evs[0]['id']}/ack", headers=H, json={"by": "test"}).json()
        assert ev["ack_by"] == "test" and ev["ack_ms"]
        assert c.get("/api/events", headers=H, params={"q": "temperature"}).json()


def test_websocket_rejects_bad_token():
    with TestClient(main.app) as c:
        try:
            with c.websocket_connect("/ws?token=bad") as ws:
                ws.receive_json()
            assert False, "should have been closed"
        except Exception:
            pass
        with c.websocket_connect("/ws?token=test-token") as ws:
            assert ws.receive_json()["type"] == "status"
