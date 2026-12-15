"""FastAPI app: REST + WebSocket for the Android app. Bearer-token auth on every data route."""
from __future__ import annotations

import asyncio
import hmac
import logging
import os
from contextlib import asynccontextmanager
from dataclasses import asdict
from typing import Optional

from fastapi import Depends, FastAPI, Header, HTTPException, Query, WebSocket, WebSocketDisconnect
from pydantic import BaseModel

from .db import now_ms
from .service import Service

logging.basicConfig(level=logging.INFO, format="%(asctime)s %(levelname)s %(name)s: %(message)s")
API_TOKEN = os.getenv("API_TOKEN", "")
svc: Optional[Service] = None


@asynccontextmanager
async def lifespan(app: FastAPI):
    global svc
    svc = Service()
    svc.start(asyncio.get_running_loop())
    yield
    svc.stop()


app = FastAPI(title="Smart Baby Monitor API", version="1.0", lifespan=lifespan)


def _check(token: Optional[str]) -> None:
    if not API_TOKEN or not token or not hmac.compare_digest(token, API_TOKEN):
        raise HTTPException(status_code=401, detail="invalid or missing token")


def require_token(authorization: Optional[str] = Header(default=None)) -> None:
    tok = authorization[7:] if authorization and authorization.lower().startswith("bearer ") else None
    _check(tok)


class AckBody(BaseModel):
    by: str = "app"


class DeliveredBody(BaseModel):
    app_rx_ms: int


@app.get("/api/health")
def health():
    return {"ok": True, "time_ms": now_ms(), "mqtt_connected": bool(svc and svc.mqtt_connected),
            "model_ready": bool(svc and svc.clf.ready)}


@app.get("/api/latest", dependencies=[Depends(require_token)])
def latest():
    return svc.latest()


@app.get("/api/readings", dependencies=[Depends(require_token)])
def readings(since_ms: int = 0, limit: int = Query(500, le=5000)):
    return svc.db.readings(svc.device, since_ms, limit)


@app.get("/api/events", dependencies=[Depends(require_token)])
def events(type: Optional[str] = None, q: Optional[str] = None, since_ms: int = 0, limit: int = Query(200, le=2000)):
    return svc.db.events(svc.device, type, q, since_ms, limit)


@app.get("/api/inferences", dependencies=[Depends(require_token)])
def inferences(since_ms: int = 0, limit: int = Query(200, le=2000)):
    """Per-window cry probabilities (no audio is stored, only these scores)."""
    return svc.db.inferences(svc.device, since_ms, limit)


@app.post("/api/events/{event_id}/ack", dependencies=[Depends(require_token)])
def ack(event_id: int, body: AckBody):
    ev = svc.ack(event_id, by=body.by)
    if not ev:
        raise HTTPException(404, "event not found")
    return ev


@app.post("/api/events/{event_id}/delivered", dependencies=[Depends(require_token)])
def delivered(event_id: int, body: DeliveredBody):
    svc.db.mark_delivered(event_id, body.app_rx_ms)
    return svc.db.event(event_id)


@app.get("/api/settings", dependencies=[Depends(require_token)])
def settings():
    return {
        "alerts": asdict(svc.cfg),
        "model": {"ready": svc.clf.ready, "threshold": svc.cfg.cry_threshold, **svc.clf.meta},
        "stale_after_s": svc.cfg.offline_after_s,
        "disclaimer": "Educational prototype - not a medical or safety-certified monitor.",
    }


@app.websocket("/ws")
async def ws(websocket: WebSocket, token: Optional[str] = None):
    try:
        _check(token)
    except HTTPException:
        await websocket.close(code=4401)
        return
    await websocket.accept()
    q: asyncio.Queue = asyncio.Queue(maxsize=200)
    svc.hub.clients.add(q)
    try:
        await websocket.send_json({"type": "status", "status": svc.latest()})
        while True:
            try:
                msg = await asyncio.wait_for(q.get(), timeout=20)
            except asyncio.TimeoutError:
                msg = {"type": "ping", "time_ms": now_ms()}
            await websocket.send_json(msg)
    except (WebSocketDisconnect, RuntimeError):
        pass
    finally:
        svc.hub.clients.discard(q)
