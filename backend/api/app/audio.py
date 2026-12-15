"""Audio window reassembly + cry inference. Audio is held in memory only and discarded
immediately after inference (privacy requirement C8): nothing is written to disk.

Wire format of each MQTT message on babymon/<dev>/audio (little-endian):
  0  4s  magic  b"BMA1"
  4  u32 win_id
  8  u16 idx        chunk index (0..n-1)
 10  u16 n          number of chunks in this window
 12  u16 sr         sample rate (Hz)
 14  u8  fmt        1 = PCM16LE mono
 15  u8  reserved
 16  u64 capture_ms epoch ms of the first sample (0 = unknown)
 24  ... PCM bytes
"""
from __future__ import annotations

import logging
import os
import struct
import threading
import time
from dataclasses import dataclass, field
from typing import Callable, Dict, Optional, Tuple

import numpy as np

from . import features

log = logging.getLogger("audio")
HDR = struct.Struct("<4sIHHHBBQ")
MAGIC = b"BMA1"


def pack_chunk(win_id: int, idx: int, n: int, sr: int, capture_ms: int, pcm: bytes) -> bytes:
    return HDR.pack(MAGIC, win_id, idx, n, sr, 1, 0, capture_ms) + pcm


@dataclass
class _Partial:
    n: int
    sr: int
    capture_ms: int
    first_rx: float
    parts: Dict[int, bytes] = field(default_factory=dict)


class Reassembler:
    def __init__(self, timeout_s: float = 5.0):
        self._p: Dict[Tuple[str, int], _Partial] = {}
        self._lock = threading.Lock()
        self.timeout_s = timeout_s
        self.dropped = 0

    def add(self, device: str, payload: bytes) -> Optional[Tuple[int, int, int, np.ndarray]]:
        """Returns (win_id, sr, capture_ms, samples_float32) when a window is complete."""
        if len(payload) < HDR.size:
            return None
        magic, win_id, idx, n, sr, fmt, _, cap = HDR.unpack_from(payload)
        if magic != MAGIC or fmt != 1 or n == 0 or idx >= n:
            return None
        key = (device, win_id)
        now = time.time()
        with self._lock:
            for k in [k for k, v in self._p.items() if now - v.first_rx > self.timeout_s]:
                del self._p[k]
                self.dropped += 1
            part = self._p.setdefault(key, _Partial(n=n, sr=sr, capture_ms=cap, first_rx=now))
            part.parts[idx] = payload[HDR.size:]
            if len(part.parts) < part.n:
                return None
            del self._p[key]
        pcm = b"".join(part.parts[i] for i in range(part.n))
        part.parts.clear()                     # drop references to the raw audio
        return win_id, part.sr, part.capture_ms, features.pcm16_to_float(pcm)


class CryClassifier:
    """Loads the trained sklearn pipeline (ml/train.py) and scores 1 s windows."""

    def __init__(self, path: str):
        self.path = path
        self.model = None
        self.threshold = 0.7
        self.meta: Dict = {}
        self.load()

    def load(self) -> bool:
        if not os.path.exists(self.path):
            log.warning("model not found at %s (cry inference disabled until trained)", self.path)
            return False
        import joblib
        bundle = joblib.load(self.path)
        self.model = bundle["model"]
        self.threshold = float(bundle.get("threshold", 0.7))
        self.meta = bundle.get("meta", {})
        log.info("model loaded: %s threshold=%.2f", self.meta.get("name", "?"), self.threshold)
        return True

    @property
    def ready(self) -> bool:
        return self.model is not None

    def predict(self, x: np.ndarray, sr: int) -> float:
        x = features.to_16k_mono(x, sr)
        if features.rms(x) < features.SILENCE_RMS:      # silence gate (no loudness feature)
            return 0.0
        if len(x) < features.WIN_SAMPLES:
            x = np.pad(x, (0, features.WIN_SAMPLES - len(x)))
        f = features.extract(x[: features.WIN_SAMPLES])[None, :]
        return float(self.model.predict_proba(f)[0, 1])
