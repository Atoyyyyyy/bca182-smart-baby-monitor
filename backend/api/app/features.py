"""Audio feature extraction shared by training (ml/train.py) and inference (backend).

Input: mono float32 waveform in [-1, 1] at 16 kHz, ~1 s long.
Output: fixed-length vector = [mean, std] of 40 log-mel bands + [mean, std] of 13 MFCCs
        + spectral centroid/rolloff/flatness/flux and zero-crossing rate statistics
        + fraction of frames with a strong harmonic peak in the 250-650 Hz cry-pitch band.
Every input is band-limited to 0-4 kHz (through 8 kHz) so that 8 kHz datasets (donateacry,
FSDD), 44.1 kHz ESC-50 and the 16 kHz live microphone all have the same bandwidth. Otherwise
the model could learn "band-limited = cry" from dataset differences. The waveform is
peak-normalised (absolute loudness is NOT a feature); `rms()` is used for a silence gate instead.
Pure NumPy/SciPy so train and serve are bit-for-bit consistent.
"""
from __future__ import annotations

import numpy as np
from scipy.fft import dct
from scipy.signal import resample_poly

SR = 16000
N_FFT = 512          # 32 ms
HOP = 256            # 16 ms
N_MELS = 40
N_MFCC = 13
FMAX = 4000.0       # common bandwidth of all sources
SILENCE_RMS = 0.002 # ~-54 dBFS: below this a window is "silent" -> p(cry) = 0
WIN_SAMPLES = SR     # 1.0 s analysis window


def _hz_to_mel(f):
    return 2595.0 * np.log10(1.0 + np.asarray(f) / 700.0)


def _mel_to_hz(m):
    return 700.0 * (10.0 ** (np.asarray(m) / 2595.0) - 1.0)


def _mel_filterbank(sr: int = SR, n_fft: int = N_FFT, n_mels: int = N_MELS, fmin: float = 50.0, fmax: float = FMAX):
    mels = np.linspace(_hz_to_mel(fmin), _hz_to_mel(fmax), n_mels + 2)
    hz = _mel_to_hz(mels)
    bins = np.floor((n_fft + 1) * hz / sr).astype(int)
    fb = np.zeros((n_mels, n_fft // 2 + 1), dtype=np.float32)
    for m in range(1, n_mels + 1):
        l, c, r = bins[m - 1], bins[m], bins[m + 1]
        c = max(c, l + 1)
        r = max(r, c + 1)
        fb[m - 1, l:c] = (np.arange(l, c) - l) / (c - l)
        fb[m - 1, c:r] = (r - np.arange(c, r)) / (r - c)
    return fb


_FB = _mel_filterbank()
_WINDOW = np.hanning(N_FFT).astype(np.float32)
_FREQS = np.fft.rfftfreq(N_FFT, 1.0 / SR)
_BAND = _FREQS <= FMAX
_FB_BAND = _FREQS[_BAND]
_CRY_BAND = (_FB_BAND >= 250) & (_FB_BAND <= 650)


def _resample(x: np.ndarray, sr_in: int, sr_out: int) -> np.ndarray:
    if sr_in == sr_out:
        return x
    g = np.gcd(int(sr_in), int(sr_out))
    return resample_poly(x, sr_out // g, int(sr_in) // g).astype(np.float32)


def to_16k_mono(x: np.ndarray, sr: int) -> np.ndarray:
    """Any rate/channels -> 16 kHz mono, band-limited to 4 kHz (via 8 kHz)."""
    x = np.asarray(x, dtype=np.float32)
    if x.ndim == 2:
        x = x.mean(axis=1)
    return _resample(_resample(x, sr, 8000), 8000, SR)


prepare = to_16k_mono


def rms(x: np.ndarray) -> float:
    return float(np.sqrt(np.mean(np.asarray(x, dtype=np.float64) ** 2))) if len(x) else 0.0


def pcm16_to_float(b: bytes) -> np.ndarray:
    return np.frombuffer(b, dtype="<i2").astype(np.float32) / 32768.0


def _frames(x: np.ndarray) -> np.ndarray:
    if len(x) < N_FFT:
        x = np.pad(x, (0, N_FFT - len(x)))
    n = 1 + (len(x) - N_FFT) // HOP
    idx = np.arange(N_FFT)[None, :] + HOP * np.arange(n)[:, None]
    return x[idx] * _WINDOW


def extract(x: np.ndarray) -> np.ndarray:
    """Feature vector for one window (float32 16 kHz mono)."""
    x = np.asarray(x, dtype=np.float32)
    x = x - float(np.mean(x)) if len(x) else x
    peak = float(np.max(np.abs(x))) if len(x) else 0.0
    xn = x / peak if peak > 1e-4 else x          # loudness-normalised copy for spectral shape
    fr = _frames(xn)
    spec_full = np.abs(np.fft.rfft(fr, axis=1)) ** 2 + 1e-10  # (T, F)
    mel = np.log(spec_full @ _FB.T + 1e-6)                     # (T, M)
    spec = spec_full[:, _BAND]                                 # 0-4 kHz only
    mfcc = dct(mel, type=2, axis=1, norm="ortho")[:, :N_MFCC]
    p = spec / spec.sum(axis=1, keepdims=True)
    centroid = (p * _FB_BAND).sum(axis=1) / FMAX
    cum = np.cumsum(p, axis=1)
    rolloff = _FB_BAND[np.argmax(cum >= 0.85, axis=1)] / FMAX
    flatness = np.exp(np.mean(np.log(spec), axis=1)) / np.mean(spec, axis=1)
    flux = np.r_[0.0, np.sqrt((np.diff(np.log(spec), axis=0) ** 2).mean(axis=1))]
    zcr = np.mean(np.abs(np.diff(np.sign(fr), axis=1)) > 0, axis=1)
    band_peak = spec[:, _CRY_BAND].max(axis=1) / spec.mean(axis=1)
    harmonic = (band_peak > 20.0).mean()

    def ms(a):
        return [float(np.mean(a)), float(np.std(a))]

    feats = (
        list(mel.mean(axis=0)) + list(mel.std(axis=0))
        + list(mfcc.mean(axis=0)) + list(mfcc.std(axis=0))
        + ms(centroid) + ms(rolloff) + ms(flatness) + ms(flux) + ms(zcr)
        + [float(harmonic)]
    )
    return np.asarray(feats, dtype=np.float32)


def windows(x: np.ndarray, hop_s: float = 0.5):
    """Split a long clip into 1 s windows (50 % overlap). Short clips are zero-padded."""
    if len(x) <= WIN_SAMPLES:
        yield np.pad(x, (0, WIN_SAMPLES - len(x)))
        return
    hop = int(hop_s * SR)
    for s in range(0, len(x) - WIN_SAMPLES + 1, hop):
        yield x[s:s + WIN_SAMPLES]


FEATURE_DIM = len(extract(np.zeros(WIN_SAMPLES, dtype=np.float32)))
