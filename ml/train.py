"""Train + evaluate the baby-cry detector (backend inference model), v3.

Run (same image/library versions as the inference service):
    bash ml/fetch_data.sh
    cd backend && MSYS_NO_PATHCONV=1 docker compose --profile ml run --rm trainer python /ml/train.py

Outputs
    /ml/models/cry_model.joblib        {"model", "threshold", "meta"} loaded by backend/api/app/audio.py
    /results/ml_eval.md                evaluation report (docs/results/ml_eval.md)
    /results/ml_metrics.json           machine-readable metrics
    /results/ml_dataset_split.csv      every clip with its split/label/source (reproducibility)

Splits (source-disjoint, fixed before training v1):
    ESC-50     folds 1-4 -> train; fold 5 -> test. ESC folds keep each freesound source in one fold.
               The v1 test set used fold-5 clips 1-2 of each non-cry class plus all 8 fold-5 crying_baby clips;
               v2 keeps exactly that set as `test` so the numbers stay comparable. The other 6 fold-5 clips per
               class were never used for any decision -> `test_fresh` (an extra false-alarm check).
    donateacry uploader UUID hashed -> 80 % train / 20 % test (no uploader in both)
    FSDD       speakers george/jackson/nicolas/yweweler/lucas -> train, theo -> test
    synthetic  room-tone noises (white/pink/brown/hum), disjoint seeds for train/test
v2 changes vs v1 (after reading the v1 error analysis, docs/results/ml_eval_v1_baseline.md):
    * all 32 fold-1-4 clips per ESC-50 class as negatives (v1: 6), for more hard negatives (animals, laughing)
    * noise augmentation: each training clip gets one copy mixed with white/pink/brown noise or a real
      ambient ESC-50 *training* recording at 0-20 dB SNR, gain -12..+6 dB (window selection uses the clean clip)
v3 changes vs v2 (after the first live test through the board's microphone, docs/results/m5_live_audio_run1.md):
    * in-room device calibration: training-split clips replayed through the laptop speaker and recorded by the RT-Spark
      (ml/record_device.py + backend/tools/live_audio_test.py --split train), plus room/fan noise, are added as
      `device` training windows (3 augmented copies each). Windows recorded while HELD-OUT test clips played form a
      separate `test_device` set, so v2 and v3 are compared on identical board recordings. Test splits are unchanged.
"""
from __future__ import annotations

import csv
import glob
import hashlib
import json
import os
import platform
import time
from collections import Counter, defaultdict

import joblib
import numpy as np
import scipy
import scipy.io.wavfile as wavfile
import sklearn
from joblib import Parallel, delayed
from sklearn.ensemble import HistGradientBoostingClassifier, RandomForestClassifier
from sklearn.linear_model import LogisticRegression
from sklearn.metrics import (average_precision_score, confusion_matrix, f1_score, precision_recall_curve,
                             precision_score, recall_score, roc_auc_score)
from sklearn.model_selection import StratifiedGroupKFold
from sklearn.pipeline import make_pipeline
from sklearn.preprocessing import StandardScaler

from app import features as F
from app.alerts import AlertConfig, AlertEngine

VERSION = "v4"
SEED = 42
DATA = "/ml/data"
OUT_MODEL = "/ml/models/cry_model.joblib"
RES = "/results"
DONATE_TEST_PCT = 20
FSDD_TEST_SPEAKER = "theo"
MAX_WIN_PER_CLIP = 6           # stops long donateacry clips dominating
REL_GATE = 0.1                 # training: drop windows < -20 dB below the clip's loudest window
HOP = F.SR // 2
AMBIENT = {"rain", "wind", "sea_waves", "crackling_fire", "vacuum_cleaner", "washing_machine", "engine", "airplane",
           "train", "helicopter", "keyboard_typing", "footsteps", "clock_tick", "water_drops", "pouring_water",
           "mouse_click", "door_wood_knock", "toilet_flush", "brushing_teeth", "chirping_birds", "thunderstorm"}


def seed_of(s: str) -> int:
    return int(hashlib.sha1(s.encode()).hexdigest(), 16) % (2 ** 31)


# ----------------------------------------------------------------------------- loading
def read_wav(path: str):
    sr, x = wavfile.read(path)
    if x.dtype == np.int16:
        x = x.astype(np.float32) / 32768.0
    elif x.dtype == np.int32:
        x = x.astype(np.float32) / 2147483648.0
    elif x.dtype == np.uint8:
        x = (x.astype(np.float32) - 128.0) / 128.0
    else:
        x = x.astype(np.float32)
    return x, sr


DEVICE_DIR = f"{DATA}/device"
DEV_PLAY_DELAY_MS = 600        # PowerShell SoundPlayer start-up: sound begins ~0.6 s after the logged t0
DEV_RX_TO_START_MS = 1050      # recorder receive time = window end + ~50 ms transfer
DEV_AUG_COPIES = 3             # device windows are few: clean + 3 augmented copies each


def device_clips():
    """1 s windows recorded through the board microphone, labelled from the play logs by time overlap."""
    raw = sorted(glob.glob(f"{DEVICE_DIR}/raw/*.wav"))
    segs = []
    for f in sorted(glob.glob(f"{DEVICE_DIR}/play_*.csv")):
        tag = os.path.basename(f)[5:-4]
        for r in csv.DictReader(open(f)):
            delay = 0 if r["source"] == "room" else DEV_PLAY_DELAY_MS
            segs.append(dict(r, tag=tag, a=int(r["t0_ms"]) + delay, b=int(r["t_end_ms"])))
    if not raw or not segs:
        return []
    sess = {}
    for t in {s["tag"] for s in segs}:
        ss = [s for s in segs if s["tag"] == t]
        sess[t] = (min(s["a"] for s in ss) - 3000, max(s["b"] for s in ss) + 8000)

    def split_of(sp):
        return "train" if sp == "train" else "test_device"

    out = []
    for f in raw:
        rx, _cap, _wid = (int(v) for v in os.path.basename(f)[:-4].split("_"))
        st = rx - DEV_RX_TO_START_MS
        en = st + 1000
        # Sessions can overlap by a few seconds at their padded edges. Pick the session whose played clip is
        # nearest (deterministic; iterating a set of tags made ~6 room windows switch split between runs).
        cand = sorted(t for t, (lo, hi) in sess.items() if lo <= st <= hi)
        if not cand:
            continue                                   # recorded outside any logged session: not used
        tag = min(cand, key=lambda t: min(max(s["a"] - en, st - s["b"], 0) for s in segs if s["tag"] == t))
        ss = [s for s in segs if s["tag"] == tag]
        ov, best = max(((min(en, s["b"]) - max(st, s["a"]), s) for s in ss), key=lambda o: o[0])
        if ov >= 600:
            out.append(dict(id=f"dev_{tag}_{rx}", paths=[f], label=int(best["label"]), source="device",
                            category=best["category"], group=best["group"], split=split_of(best["split"]),
                            clip=best["clip"], t=rx, tag=tag))
        elif all(st - s["b"] >= 1500 or s["a"] - en >= 300 for s in ss):   # well clear of every played clip
            out.append(dict(id=f"dev_{tag}_{rx}", paths=[f], label=0, source="device", category="room_gap",
                            group=f"room:{tag}", split=split_of(ss[0]["split"]), clip=f"room_{tag}", t=rx, tag=tag))
    return out


def clip_list():
    clips = []
    rows = list(csv.DictReader(open(f"{DATA}/esc50/esc50.csv")))
    on_disk = {os.path.basename(f) for f in glob.glob(f"{DATA}/esc50/audio/*.wav")}
    f5_rank = defaultdict(int)
    for r in rows:                                    # CSV order defines the v1 test subset
        if r["filename"] not in on_disk:
            continue
        if r["fold"] == "5":
            k = f5_rank[r["category"]]
            f5_rank[r["category"]] += 1
            split = "test" if (r["category"] == "crying_baby" or k < 2) else "test_fresh"
        else:
            split = "train"
        clips.append(dict(id=r["filename"], paths=[f"{DATA}/esc50/audio/{r['filename']}"],
                          label=int(r["category"] == "crying_baby"), source="esc50", category=r["category"],
                          group=f"esc:{r['src_file']}", split=split))
    for f in sorted(glob.glob(f"{DATA}/donateacry/repo/donateacry_corpus_cleaned_and_updated_data/*/*.wav")):
        name = os.path.basename(f)
        uploader = name[:36]
        h = int(hashlib.sha1(uploader.encode()).hexdigest(), 16) % 100
        clips.append(dict(id=name, paths=[f], label=1, source="donateacry",
                          category="cry_" + os.path.basename(os.path.dirname(f)), group=f"dac:{uploader}",
                          split="test" if h < DONATE_TEST_PCT else "train"))
    by_spk = defaultdict(list)
    for f in sorted(glob.glob(f"{DATA}/fsdd/repo/recordings/*.wav")):
        d, spk, idx = os.path.basename(f)[:-4].split("_")
        by_spk[spk].append((int(idx), int(d), f))
    for spk, items in sorted(by_spk.items()):
        items.sort()
        for i in range(0, len(items) - 5, 6):
            clips.append(dict(id=f"fsdd_{spk}_{i:03d}", paths=[p for _, _, p in items[i:i + 6]], label=0,
                              source="fsdd", category="adult_speech", group=f"fsdd:{spk}",
                              split="test" if spk == FSDD_TEST_SPEAKER else "train"))
    for i in range(60):
        clips.append(dict(id=f"synth_{i:02d}", paths=[], label=0, source="synthetic",
                          category=["white_noise", "pink_noise", "brown_noise", "mains_hum"][i % 4],
                          group=f"syn:{i}", split="test" if i >= 48 else "train"))
    # v4: synthetic melodies (TRAIN ONLY). The real music recordings below are never trained on.
    for i in range(N_SYNTH_MUSIC):
        clips.append(dict(id=f"synmus_{i:03d}", paths=[], label=0, source="synthetic_music",
                          category=f"music_{MUSIC_TIMBRES[i % len(MUSIC_TIMBRES)]}", group=f"synmus:{i}", split="train"))
    # real music, 5 s excerpts of 11 openly licensed recordings (ml/music_testset.py): TEST ONLY
    for f in sorted(glob.glob(f"{DATA}/music/wav/music_*.wav")):
        track = os.path.basename(f)[6:-4].rsplit("_", 1)[0]
        clips.append(dict(id=os.path.basename(f), paths=[f], label=0, source="music", category=f"music:{track}",
                          group=f"music:{track}", split="test"))
    return clips


N_SYNTH_MUSIC = 300
MUSIC_TIMBRES = ["brass", "string", "flute", "voice", "organ", "pluck", "chords", "music_box"]
VOWELS = [(730, 1090), (270, 2290), (300, 870), (530, 1840), (570, 840)]


def _note(timbre: str, f0: float, m: int, r) -> np.ndarray:
    t = np.arange(m) / F.SR
    vib = 0.0
    if timbre in ("string", "voice", "flute"):
        vib = r.uniform(0.002, 0.008) * np.sin(2 * np.pi * r.uniform(4.5, 6.5) * t + r.uniform(0, 6.28))
    ph = 2 * np.pi * np.cumsum(f0 * (1 + vib)) / F.SR
    if timbre == "brass":
        amps = [k ** -0.6 for k in range(1, 13)]
    elif timbre in ("string", "chords"):
        amps = [k ** -1.0 for k in range(1, 11)]
    elif timbre == "flute":
        amps = [1.0, 0.35, 0.12, 0.05]
    elif timbre == "voice":
        f1, f2 = VOWELS[int(r.integers(len(VOWELS)))]
        amps = [k ** -1.0 * (1 + 3 * np.exp(-((k * f0 - f1) / 150) ** 2) + 2 * np.exp(-((k * f0 - f2) / 200) ** 2))
                for k in range(1, 16)]
    elif timbre == "organ":
        amps = [1.0, 0.5, 0.6, 0.25, 0.4, 0.15, 0.2, 0.1]
    elif timbre == "music_box":
        amps = [1.0, 0.05, 0.35, 0.02, 0.15]
    else:                                                   # pluck
        amps = [k ** -1.3 for k in range(1, 9)]
    y = sum(a * np.sin(k * ph) for k, a in enumerate(amps, 1) if k * f0 < 3900)
    att = int((0.003 if timbre in ("pluck", "music_box") else r.uniform(0.01, 0.06)) * F.SR)
    rel = int(0.03 * F.SR)
    env = np.ones(m, np.float32)
    env[:att] = np.linspace(0, 1, min(att, m))[:len(env[:att])]
    env[max(0, m - rel):] *= np.linspace(1, 0, len(env[max(0, m - rel):]))
    if timbre in ("pluck", "music_box"):
        env *= np.exp(-t / r.uniform(0.15, 0.6))
    out = np.asarray(y, np.float32) * env
    if timbre == "flute":
        out += 0.03 * r.standard_normal(m).astype(np.float32) * env
    return out


def synth_music(kind: str, seed: int, secs: float = 4.0) -> np.ndarray:
    """A random melody in a major/minor scale (optionally with chords/bass and room reverb). Teaches the model that
    stable, stepwise musical pitches are not a cry: real music recordings are only used for testing."""
    r = np.random.default_rng(5000 + seed)
    timbre = kind.split("_", 1)[1]
    n = int(secs * F.SR)
    out = np.zeros(n, np.float32)
    scale = [0, 2, 4, 5, 7, 9, 11] if r.random() < 0.6 else [0, 2, 3, 5, 7, 8, 10]
    root = int(r.integers(55, 77))
    beat = r.uniform(0.12, 0.7)
    pos, deg = 0, int(r.integers(0, 7))
    while pos < n:
        m = max(1, int(beat * float(r.choice([0.5, 1, 1, 1, 2, 3])) * F.SR))
        deg = int(np.clip(deg + int(r.choice([-3, -2, -1, -1, 0, 1, 1, 2, 3])), -3, 12))
        f0 = 440.0 * 2 ** ((root + 12 * (deg // 7) + scale[deg % 7] - 69) / 12)
        if timbre == "chords":
            seg = sum(_note("string", f0 * 2 ** (iv / 12), m, r) for iv in (0, scale[2], 7)) / 2
        else:
            seg = _note(timbre, f0, m, r)
        out[pos:pos + m] += seg[:n - pos]
        pos += m
    if r.random() < 0.5:                                    # bass / accompaniment
        pos = 0
        while pos < n:
            m = int(beat * 2 * F.SR)
            f0 = 440.0 * 2 ** ((root - 12 - 69 + int(r.choice([0, 7, 5]))) / 12)
            out[pos:pos + m] += 0.5 * _note("pluck" if r.random() < 0.5 else "organ", f0, m, r)[:n - pos]
            pos += m
    if r.random() < 0.7:                                    # simple room reverb
        L = int(r.uniform(0.05, 0.4) * F.SR)
        ir = (r.standard_normal(L) * np.exp(-np.arange(L) / (L / 5))).astype(np.float32)
        wet = np.convolve(out, ir)[:n]
        out = out + r.uniform(0.1, 0.4) * wet / (np.max(np.abs(wet)) + 1e-9) * np.max(np.abs(out))
    out /= np.max(np.abs(out)) + 1e-9
    return (out * float(r.uniform(0.05, 0.5))).astype(np.float32)


def synth(kind: str, seed: int, secs: float = 4.0) -> np.ndarray:
    r = np.random.default_rng(1000 + seed)
    n = int(secs * F.SR)
    w = r.standard_normal(n).astype(np.float32)
    if kind == "pink_noise":
        spec = np.fft.rfft(w)
        spec /= np.sqrt(np.maximum(np.arange(len(spec)), 1))
        w = np.fft.irfft(spec, n).astype(np.float32)
    elif kind == "brown_noise":
        w = np.cumsum(w).astype(np.float32)
        w -= np.convolve(w, np.ones(400) / 400, mode="same")
    elif kind == "mains_hum":
        t = np.arange(n) / F.SR
        f0 = r.choice([50.0, 60.0])
        w = sum(np.sin(2 * np.pi * f0 * k * t) / k for k in range(1, 8)).astype(np.float32) + 0.05 * w
    w /= np.max(np.abs(w)) + 1e-9
    return w * float(r.uniform(0.01, 0.3))


def load_clip(c) -> np.ndarray:
    if c["source"] == "synthetic":
        x = synth(c["category"], int(c["id"].split("_")[1]))
    elif c["source"] == "synthetic_music":
        x = synth_music(c["category"], int(c["id"].split("_")[1]))
    else:
        parts = []
        for p in c["paths"]:
            y, sr = read_wav(p)
            parts.append(F.prepare(y, sr))
            if c["source"] == "fsdd":
                parts.append(np.zeros(int(0.08 * F.SR), np.float32))
        x = np.concatenate(parts)
    if len(x) < F.WIN_SAMPLES:
        x = np.pad(x, (0, F.WIN_SAMPLES - len(x)))
    return x.astype(np.float32)


def mix_at_snr(x: np.ndarray, n: np.ndarray, snr_db: float) -> np.ndarray:
    n = np.resize(n, len(x)).astype(np.float32)
    ps, pn = float(np.mean(x ** 2)) + 1e-12, float(np.mean(n ** 2)) + 1e-12
    return (x + n * np.sqrt(ps / (pn * 10 ** (snr_db / 10)))).astype(np.float32)


def augment(x: np.ndarray, seed: int, ambient_paths) -> np.ndarray:
    r = np.random.default_rng(seed)
    kind = int(r.integers(0, 4))
    if kind < 3:
        n = synth(["white_noise", "pink_noise", "brown_noise"][kind], 10_000 + seed % 100_000, len(x) / F.SR + 0.1)
    else:
        y, sr = read_wav(ambient_paths[int(r.integers(len(ambient_paths)))])
        n = F.prepare(y, sr)
    y = mix_at_snr(x, n, float(r.uniform(0, 20))) * float(10 ** (r.uniform(-12, 6) / 20))
    return np.clip(y, -1, 1)


def select_starts(x: np.ndarray, seed: int):
    starts = list(range(0, len(x) - F.WIN_SAMPLES + 1, HOP))
    e = np.array([F.rms(x[s:s + F.WIN_SAMPLES]) for s in starts])
    keep = [s for s, v in zip(starts, e) if v >= max(F.SILENCE_RMS, REL_GATE * e.max())]
    if len(keep) > MAX_WIN_PER_CLIP:
        r = np.random.default_rng(seed)
        keep = sorted(r.choice(keep, MAX_WIN_PER_CLIP, replace=False).tolist())
    return keep


def train_clip_features(c, ambient_paths, augment_on: bool):
    seed = seed_of(c["id"])
    x = load_clip(c)
    starts = select_starts(x, seed)
    feats = [F.extract(x[s:s + F.WIN_SAMPLES]) for s in starts]
    if augment_on and starts:
        for k in range(DEV_AUG_COPIES if c["source"] == "device" else 1):
            xa = augment(x, seed + k, ambient_paths)
            feats += [F.extract(xa[s:s + F.WIN_SAMPLES]) for s in starts]
    return feats


def stream_windows(x: np.ndarray):
    """Deployment-like: consecutive non-overlapping 1 s windows (what the device / audio node sends)."""
    n = max(1, len(x) // F.WIN_SAMPLES)
    return [np.pad(x[i * F.WIN_SAMPLES:(i + 1) * F.WIN_SAMPLES], (0, max(0, F.WIN_SAMPLES - len(x[i * F.WIN_SAMPLES:]))))
            for i in range(n)]


# ----------------------------------------------------------------------------- helpers
def prob_gated(model, ws) -> np.ndarray:
    X = np.stack([F.extract(w) for w in ws])
    p = model.predict_proba(X)[:, 1]
    p[np.array([F.rms(w) < F.SILENCE_RMS for w in ws])] = 0.0
    return p


def episode_fires(probs, thr) -> bool:
    eng = AlertEngine(AlertConfig(cry_threshold=thr))
    return any(eng.on_cry_window(float(p), float(t)) for t, p in enumerate(probs))


def prf(y, yhat):
    return dict(precision=round(float(precision_score(y, yhat, zero_division=0)), 3),
                recall=round(float(recall_score(y, yhat, zero_division=0)), 3),
                f1=round(float(f1_score(y, yhat, zero_division=0)), 3),
                confusion=confusion_matrix(y, yhat, labels=[0, 1]).tolist())


def md_cm(cm, title):
    (tn, fp), (fn, tp) = cm
    return (f"**{title}**\n\n| | predicted non-cry | predicted cry |\n|---|---:|---:|\n"
            f"| **actual non-cry** | {tn} (TN) | {fp} (FP) |\n| **actual cry** | {fn} (FN) | {tp} (TP) |\n")


def evaluate_clips(model, thr, clips, audio):
    rows, yw, pw = [], [], []
    for c in clips:
        x = audio[c["id"]]
        starts = list(range(0, len(x) - F.WIN_SAMPLES + 1, HOP))
        e = np.array([F.rms(x[s:s + F.WIN_SAMPLES]) for s in starts])
        ws = [x[s:s + F.WIN_SAMPLES] for s, v in zip(starts, e) if v >= max(F.SILENCE_RMS, REL_GATE * e.max())]
        if ws:
            yw += [c["label"]] * len(ws)
            pw += list(prob_gated(model, ws))
        sp = prob_gated(model, stream_windows(x))
        rows.append(dict(clip=c["id"], source=c["source"], category=c["category"], label=c["label"],
                         fired=int(episode_fires(sp, thr)), max_p=round(float(sp.max()), 3), n_win=len(sp)))
    return rows, np.array(yw), np.array(pw)


# ----------------------------------------------------------------------------- main
def main():
    t_start = time.time()
    clips = clip_list() + device_clips()
    os.makedirs(RES, exist_ok=True)
    os.makedirs(os.path.dirname(OUT_MODEL), exist_ok=True)
    with open(f"{RES}/ml_dataset_split.csv", "w", newline="") as fh:
        w = csv.writer(fh)
        w.writerow(["clip", "split", "label", "source", "category", "group"])
        for c in clips:
            w.writerow([c["id"], c["split"], c["label"], c["source"], c["category"], c["group"]])
    print(f"clips: {len(clips)}  " + str(sorted(Counter((c['split'], c['label']) for c in clips).items())))

    train = [c for c in clips if c["split"] == "train"]
    ambient = sorted(c["paths"][0] for c in train if c["source"] == "esc50" and c["category"] in AMBIENT)
    feats = Parallel(n_jobs=-1, batch_size=8)(delayed(train_clip_features)(c, ambient, True) for c in train)
    Xtr, ytr, gtr = [], [], []
    for c, fl in zip(train, feats):
        Xtr += fl
        ytr += [c["label"]] * len(fl)
        gtr += [c["group"]] * len(fl)
    Xtr, ytr, gtr = np.stack(Xtr), np.array(ytr), np.array(gtr)
    print(f"train windows: {len(ytr)} (cry {ytr.sum()}, non-cry {(ytr == 0).sum()}) in {time.time() - t_start:.0f}s")

    candidates = {
        "logreg": lambda: make_pipeline(StandardScaler(), LogisticRegression(C=0.5, class_weight="balanced", max_iter=5000)),
        "random_forest": lambda: RandomForestClassifier(n_estimators=300, min_samples_leaf=2, class_weight="balanced_subsample",
                                                        n_jobs=-1, random_state=SEED),
        "hist_gboost": lambda: HistGradientBoostingClassifier(max_iter=400, learning_rate=0.06, l2_regularization=1.0,
                                                              class_weight="balanced", random_state=SEED),
    }
    cv = StratifiedGroupKFold(n_splits=4, shuffle=True, random_state=SEED)
    cv_res, oof = {}, {}
    for name, mk in candidates.items():
        p = np.zeros(len(ytr))
        for tr, va in cv.split(Xtr, ytr, gtr):
            p[va] = mk().fit(Xtr[tr], ytr[tr]).predict_proba(Xtr[va])[:, 1]
        oof[name] = p
        cv_res[name] = dict(roc_auc=round(float(roc_auc_score(ytr, p)), 4),
                            avg_precision=round(float(average_precision_score(ytr, p)), 4))
        print(f"cv {name}: {cv_res[name]}")
    best = max(cv_res, key=lambda k: cv_res[k]["avg_precision"])
    pr, rc, th = precision_recall_curve(ytr, oof[best])
    f1s = 2 * pr[:-1] * rc[:-1] / np.maximum(pr[:-1] + rc[:-1], 1e-9)
    thr = float(np.clip(th[int(np.argmax(f1s))], 0.3, 0.9))
    val = prf(ytr, (oof[best] >= thr).astype(int))
    print(f"chosen {best}, threshold {thr:.3f}, val {val}")
    model = candidates[best]().fit(Xtr, ytr)

    # ---------------- test sets
    test = [c for c in clips if c["split"] == "test"]
    fresh = [c for c in clips if c["split"] == "test_fresh"]
    audio = dict(zip([c["id"] for c in test + fresh],
                     Parallel(n_jobs=-1, batch_size=8)(delayed(load_clip)(c) for c in test + fresh)))
    clip_rows, yw, pw = evaluate_clips(model, thr, test, audio)
    win = prf(yw, (pw >= thr).astype(int))
    win.update(roc_auc=round(float(roc_auc_score(yw, pw)), 4), avg_precision=round(float(average_precision_score(yw, pw)), 4))
    clip = prf(np.array([r["label"] for r in clip_rows]), np.array([r["fired"] for r in clip_rows]))
    fresh_rows, _, _ = evaluate_clips(model, thr, fresh, audio)
    fresh_fp = sum(r["fired"] for r in fresh_rows)
    print(f"TEST windows {win}\nTEST clips  {clip}\nFRESH negatives false alarms {fresh_fp}/{len(fresh_rows)}")

    per_src = defaultdict(lambda: [0, 0])
    for r in clip_rows:
        k = (r["source"], "cry" if r["label"] else "non-cry")
        per_src[k][0] += r["fired"] == r["label"]
        per_src[k][1] += 1
    all_neg = [r for r in clip_rows + fresh_rows if r["label"] == 0]
    fp_cat = Counter(r["category"] for r in all_neg if r["fired"])
    neg_cat_total = Counter(r["category"] for r in all_neg)
    fn_rows = sorted([r for r in clip_rows if r["label"] == 1 and not r["fired"]], key=lambda r: r["max_p"])
    fp_rows = sorted([r for r in clip_rows if r["label"] == 0 and r["fired"]], key=lambda r: -r["max_p"])

    # robustness (episode recall on test cries). Noise seeds 500+ and fold-5 ambient recordings were never used in training.
    cry_test = [c for c in test if c["label"] == 1]
    neg_test = [c for c in test if c["label"] == 0]
    amb_test = [audio[c["id"]] for c in fresh if c["category"] in AMBIENT]
    robust = {}
    for snr in (20, 10, 5):
        hit = sum(episode_fires(prob_gated(model, stream_windows(np.clip(mix_at_snr(audio[c["id"]], synth("pink_noise", 500 + i, 8), snr), -1, 1))), thr)
                  for i, c in enumerate(cry_test))
        robust[f"pink noise (unseen seeds) SNR {snr} dB"] = round(hit / len(cry_test), 3)
    for snr in (20, 10):
        hit = sum(episode_fires(prob_gated(model, stream_windows(np.clip(mix_at_snr(audio[c["id"]], amb_test[i % len(amb_test)], snr), -1, 1))), thr)
                  for i, c in enumerate(cry_test))
        robust[f"real ambient recordings (ESC fold 5, unseen) SNR {snr} dB"] = round(hit / len(cry_test), 3)
    for g in (0.1, 3.0):
        hit = sum(episode_fires(prob_gated(model, stream_windows(np.clip(audio[c["id"]] * g, -1, 1))), thr) for c in cry_test)
        robust[f"gain x{g}"] = round(hit / len(cry_test), 3)

    # ---------------- device-channel test set (held-out clips recorded through the board), v2 vs v3
    dev_test = sorted([c for c in clips if c["split"] == "test_device"], key=lambda c: c["t"])
    device = {}
    if dev_test:
        dws = [load_clip(c)[:F.WIN_SAMPLES] for c in dev_test]
        Xd = np.stack([F.extract(w) for w in dws])
        silent = np.array([F.rms(w) < F.SILENCE_RMS for w in dws])
        yd = np.array([c["label"] for c in dev_test])
        models = {}
        for old in ("v2", "v3"):
            if os.path.exists(f"/ml/models/cry_model_{old}.joblib"):
                b = joblib.load(f"/ml/models/cry_model_{old}.joblib")
                models[old] = (b["model"], float(b["threshold"]))
        models[VERSION] = (model, thr)
        for name, (mdl, th) in models.items():
            pd_ = mdl.predict_proba(Xd)[:, 1]
            pd_[silent] = 0.0
            d = prf(yd, (pd_ >= th).astype(int))
            if 0 < yd.sum() < len(yd):
                d["roc_auc"] = round(float(roc_auc_score(yd, pd_)), 4)
            per_clip = defaultdict(list)
            for c, pv in zip(dev_test, pd_):
                if c["category"] != "room_gap":
                    per_clip[(c["tag"], c["clip"], c["label"], c["category"])].append(float(pv))
            ep = [(k[2], int(episode_fires(v, th)), k[3], round(max(v), 3), len(v)) for k, v in per_clip.items()]
            room = pd_[np.array([c["category"] == "room_gap" for c in dev_test])]
            d["episode"] = prf(np.array([e[0] for e in ep]), np.array([e[1] for e in ep])) if ep else None
            d["room_windows"] = dict(n=int(len(room)), above_thr=int((room >= th).sum()))
            d["clips"] = [dict(label=e[0], fired=e[1], category=e[2], max_p=e[3], windows=e[4]) for e in ep]
            d["threshold"] = round(th, 3)
            device[name] = d
            print(f"DEVICE test {name}: windows {len(yd)} P/R/F1 {d['precision']}/{d['recall']}/{d['f1']}  "
                  f"episodes {d['episode'] and d['episode']['confusion']}  room>thr {d['room_windows']}")

    lat_ws = [w for c in test[:60] for w in stream_windows(audio[c["id"]])][:200]
    lat = []
    for w in lat_ws:
        t0 = time.perf_counter()
        model.predict_proba(F.extract(w)[None, :])
        lat.append((time.perf_counter() - t0) * 1000)
    latency = dict(mean_ms=round(float(np.mean(lat)), 2), p95_ms=round(float(np.percentile(lat, 95)), 2), n=len(lat))

    meta = dict(name=f"cry-{best}-{VERSION}", algorithm=best, trained_at=time.strftime("%Y-%m-%dT%H:%M:%S%z"),
                feature_dim=int(F.FEATURE_DIM), sr=F.SR, window_s=1.0, fmax_hz=F.FMAX, silence_rms=F.SILENCE_RMS,
                seed=SEED, sklearn=sklearn.__version__, numpy=np.__version__, scipy=scipy.__version__,
                python=platform.python_version(), n_train_windows=int(len(ytr)))
    joblib.dump({"model": model, "threshold": thr, "meta": meta}, OUT_MODEL, compress=3)
    size_kb = os.path.getsize(OUT_MODEL) / 1024

    v1 = json.load(open(f"{RES}/ml_metrics_v1.json")) if os.path.exists(f"{RES}/ml_metrics_v1.json") else None
    metrics = dict(meta=meta, threshold=round(thr, 3), cv=cv_res, device_test=device, validation=val, test_windows=win, test_clips=clip,
                   fresh_negatives=dict(false_alarms=fresh_fp, clips=len(fresh_rows)),
                   per_source={f"{a}/{b}": f"{c_}/{d}" for (a, b), (c_, d) in sorted(per_src.items())},
                   false_positive_categories=dict(fp_cat), robustness=robust, latency=latency, model_kb=round(size_kb, 1),
                   counts=dict(train_clips=len(train), test_clips=len(test), test_cry_clips=len(cry_test),
                               test_noncry_clips=len(neg_test), fresh_negative_clips=len(fresh),
                               test_windows=int(len(yw)), test_cry_windows=int(yw.sum())))
    json.dump(metrics, open(f"{RES}/ml_metrics.json", "w"), indent=2)

    # ---------------- markdown report
    L = ["# Cry detection: model evaluation\n",
         f"_Generated by `ml/train.py` ({VERSION}) on {meta['trained_at']}. Seed {SEED}. Python {meta['python']}, "
         f"scikit-learn {meta['sklearn']}, NumPy {meta['numpy']}, SciPy {meta['scipy']}, the same Docker image as "
         "the inference service. Reproduce: `bash ml/fetch_data.sh`, then `cd backend && docker compose --profile ml run --rm trainer python /ml/train.py`._\n",
         "## 1. Task and pipeline\n",
         "Binary classification of **1-second audio windows** as `cry` / `non_cry`, done on the backend. "
         "Features (`backend/api/app/features.py`, shared by training and serving) are the mean and std of 40 log-mel bands and "
         "13 MFCCs, spectral centroid, roll-off, flatness, flux, ZCR, and a cry-pitch (250-650 Hz) harmonicity ratio: "
         f"**{F.FEATURE_DIM} values** in total. All audio is band-limited to 0-4 kHz (via 8 kHz) so the 8 kHz and 44.1 kHz datasets and the "
         "16 kHz live microphone share one bandwidth. Audio is peak-normalised, so loudness is not a feature. "
         f"A silence gate (RMS < {F.SILENCE_RMS}) forces p = 0. An alert needs **2 of the last 3 windows** at or above the threshold "
         "(the production `AlertEngine` in `backend/api/app/alerts.py` is called directly by this evaluation). "
         "Raw audio is deleted from memory right after inference and is never stored.\n",
         "## 2. Data and split (source-disjoint)\n",
         "| Source | Licence | Used as | Train clips | Test clips | Split rule |\n|---|---|---|---:|---:|---|"]
    src_rule = {"esc50": ("CC BY-NC 3.0", "cry = `crying_baby`; 49 other classes = hard negatives", "folds 1-4 / fold 5"),
                "donateacry": ("see repo README", "cry (hungry, tired, discomfort, belly pain, burping)", f"uploader UUID hash, {DONATE_TEST_PCT}% test"),
                "fsdd": ("CC BY-SA 4.0", "adult speech negatives (6-utterance sequences)", f"speaker `{FSDD_TEST_SPEAKER}` held out"),
                "synthetic": ("generated", "room tone: white/pink/brown noise, mains hum", "disjoint seeds"),
                "synthetic_music": ("generated", "v4: random melodies, 8 timbres (brass, string, flute, voice, organ, "
                                    "pluck, chords, music box), bass, reverb", "train only"),
                "music": ("CC BY / CC BY-NC / PD (per file)", "11 real music recordings, 5 s excerpts "
                          "(`ml_eval_music.md`)", "**test only**, never trained on"),
                "device": ("own recording", "the dataset clips above replayed through the laptop speaker and recorded by the "
                           "board's ES8388 mic (1 s windows), plus room/fan noise",
                           "follows the replayed clip's split; held-out clips -> `test_device`")}
    for s, (lic, use, rule) in src_rule.items():
        ntr = sum(1 for c in clips if c["source"] == s and c["split"] == "train")
        nte = sum(1 for c in clips if c["source"] == s and c["split"] in ("test", "test_device"))
        L.append(f"| {s} | {lic} | {use} | {ntr} | {nte} | {rule} |")
    L.append(f"\nTraining windows (1 s, 50 % overlap, silent windows dropped, max {MAX_WIN_PER_CLIP} per clip, plus one "
             f"noise-augmented copy of each): **{len(ytr)}** ({int(ytr.sum())} cry / {int((ytr == 0).sum())} non-cry). "
             f"Test: **{len(cry_test)} cry clips and {len(neg_test)} non-cry clips**, {len(yw)} windows. Plus a **fresh** "
             f"set of {len(fresh)} more ESC-50 fold-5 non-cry clips that no decision was based on. No source, uploader or speaker "
             "appears in both train and test. The full list is in `docs/results/ml_dataset_split.csv`.\n")
    L.append("## 3. Model selection and threshold (training split only)\n")
    L.append("Grouped 4-fold CV (`StratifiedGroupKFold`, grouped by source clip / uploader / speaker):\n")
    L.append("| Model | ROC-AUC | Average precision |\n|---|---:|---:|")
    for k, v in cv_res.items():
        L.append(f"| {k}{' **(chosen)**' if k == best else ''} | {v['roc_auc']} | {v['avg_precision']} |")
    L.append(f"\nThe threshold that maximises F1 on the out-of-fold validation predictions is **{thr:.3f}**. "
             f"Validation P/R/F1 = {val['precision']}/{val['recall']}/{val['f1']}.\n")
    L.append("## 4. Test results\n")
    L.append(f"### 4.1 Window level ({len(yw)} windows)\n")
    L.append(f"Precision **{win['precision']}**, recall **{win['recall']}**, F1 **{win['f1']}**, "
             f"ROC-AUC {win['roc_auc']}, AP {win['avg_precision']}.\n")
    L.append(md_cm(win["confusion"], f"Window confusion matrix (threshold {thr:.2f})"))
    L.append(f"### 4.2 Episode level: what the parent sees ({len(test)} clips, 2-of-3 rule)\n")
    L.append(f"Precision **{clip['precision']}**, recall **{clip['recall']}**, F1 **{clip['f1']}**.\n")
    L.append(md_cm(clip["confusion"], "Clip confusion matrix (alert fired / not fired)"))
    L.append("| Source / class | Correct / total |\n|---|---:|")
    for (a, b), (c_, d) in sorted(per_src.items()):
        L.append(f"| {a} / {b} | {c_}/{d} |")
    L.append(f"| **fresh ESC-50 fold-5 negatives** | {len(fresh_rows) - fresh_fp}/{len(fresh_rows)} "
             f"(false-alarm rate {fresh_fp / max(1, len(fresh_rows)):.1%}) |")
    L.append("\n### 4.3 False positives (non-cry clips that would alert)\n")
    if fp_rows:
        L.append("| Clip | Category | max p |\n|---|---|---:|")
        for r in fp_rows[:15]:
            L.append(f"| {r['clip']} | {r['category']} | {r['max_p']} |")
    L.append("\nFalse alarms by category (test + fresh negatives): " +
             (", ".join(f"{k} {v}/{neg_cat_total[k]}" for k, v in fp_cat.most_common()) or "none") + ".\n")
    L.append("### 4.4 Missed cries (false negatives)\n")
    if fn_rows:
        L.append("| Clip | Category | max p | windows |\n|---|---|---:|---:|")
        for r in fn_rows[:15]:
            L.append(f"| {r['clip']} | {r['category']} | {r['max_p']} | {r['n_win']} |")
        L.append("\nA high `max p` with no alert means only one window crossed the threshold. The 2-of-3 rule then holds the "
                 "alert back, which is the intended trade-off against single-window false alarms.")
    else:
        L.append("None.")
    L.append("\n### 4.5 Robustness (episode recall on the test cries)\n")
    L.append("| Condition | Recall |\n|---|---:|")
    L.append(f"| clean | {clip['recall']} |")
    for k, v in robust.items():
        L.append(f"| {k} | {v} |")
    L.append(f"\n### 4.6 Latency and size\n\nFeature extraction plus inference per 1 s window, on the backend CPU "
             f"(single thread): mean **{latency['mean_ms']} ms**, p95 **{latency['p95_ms']} ms** (n={latency['n']}). "
             f"Model file: {size_kb:.0f} KB.\n")
    if v1:
        L.append("## 5. Iteration history (v1 to v2)\n")
        L.append("v1 (`docs/results/ml_eval_v1_baseline.md`) used only 6 ESC-50 clips per non-cry class and no augmentation. "
                 "Its error analysis showed animal sounds causing false alarms and collapse under noise. v2 changed only the "
                 "**training** data (more negatives and noise augmentation). The test set stayed identical.\n")
        L.append("| Metric (same test set) | v1 | v2 |\n|---|---:|---:|")
        L.append(f"| window F1 | {v1['test_windows']['f1']} | {win['f1']} |")
        L.append(f"| window ROC-AUC | {v1['test_windows']['roc_auc']} | {win['roc_auc']} |")
        L.append(f"| episode precision | {v1['test_clips']['precision']} | {clip['precision']} |")
        L.append(f"| episode recall | {v1['test_clips']['recall']} | {clip['recall']} |")
        L.append(f"| episode F1 | {v1['test_clips']['f1']} | {clip['f1']} |")
        L.append(f"| false alarms on test negatives | {v1['test_clips']['confusion'][0][1]}/{sum(v1['test_clips']['confusion'][0])} | {clip['confusion'][0][1]}/{sum(clip['confusion'][0])} |")
        for k, v in v1.get("robustness", {}).items():
            if "snr_10" in k:
                L.append(f"| recall, pink noise 10 dB | {v} | {robust.get('pink noise (unseen seeds) SNR 10 dB')} |")
        L.append("")
    v2m = json.load(open(f"{RES}/ml_metrics_v2.json")) if os.path.exists(f"{RES}/ml_metrics_v2.json") else None
    if device:
        L.append("## 5b. v3: in-room calibration with the board's microphone\n")
        L.append("The first live test (`m5_live_audio_run1.md`) showed a domain gap. Cries replayed through the laptop speaker "
                 "and heard by the ES8388 mic scored much lower than in the offline test, and the steady noise of the room's "
                 "electric fan scored as high as 0.9. v3 adds **calibration windows recorded through the board** to the "
                 "training data (training-split clips only, plus room/fan noise). All held-out recordings were kept out of training. "
                 f"Device training windows: {sum(1 for c in train if c['source'] == 'device')} (before augmentation). "
                 f"Device test windows: {len(dev_test)}.\n")
        L.append("| Metric (identical board recordings of held-out clips) | " + " | ".join(device) + " |\n|---|" + "---:|" * len(device))
        rows_ = [("window precision", lambda d: d["precision"]), ("window recall", lambda d: d["recall"]),
                 ("window F1", lambda d: d["f1"]), ("window ROC-AUC", lambda d: d.get("roc_auc", "-")),
                 ("episode recall (cry clips alerted)",
                  lambda d: f"{d['episode']['confusion'][1][1]}/{sum(d['episode']['confusion'][1])}" if d["episode"] else "-"),
                 ("episode false alarms (non-cry clips)",
                  lambda d: f"{d['episode']['confusion'][0][1]}/{sum(d['episode']['confusion'][0])}" if d["episode"] else "-"),
                 ("room/fan windows above threshold", lambda d: f"{d['room_windows']['above_thr']}/{d['room_windows']['n']}"),
                 ("threshold", lambda d: d["threshold"])]
        for lab, f_ in rows_:
            L.append(f"| {lab} | " + " | ".join(str(f_(d)) for d in device.values()) + " |")
        if v2m:
            L.append("\nThe offline test set (section 4) for comparison:\n")
            L.append(f"| Metric (offline test set) | v2 | {VERSION} |\n|---|---:|---:|")
            L.append(f"| window F1 | {v2m['test_windows']['f1']} | {win['f1']} |")
            L.append(f"| episode F1 | {v2m['test_clips']['f1']} | {clip['f1']} |")
            L.append(f"| episode recall | {v2m['test_clips']['recall']} | {clip['recall']} |")
            L.append(f"| fresh-negative false alarms | {v2m['fresh_negatives']['false_alarms']}/{v2m['fresh_negatives']['clips']} "
                     f"| {fresh_fp}/{len(fresh_rows)} |")
        L.append("\nThe calibration data comes from one room, one board and one speaker. It adapts the model to this deployment "
                 "(the electric fan and the mic's response) but does not make it more general. A different room would need its "
                 "own short recording session.\n")
    music_test = [c for c in test if c["source"] == "music"]
    if music_test:
        mres = {}
        for old in ("v3",):
            if os.path.exists(f"/ml/models/cry_model_{old}.joblib"):
                b = joblib.load(f"/ml/models/cry_model_{old}.joblib")
                rr, _, _ = evaluate_clips(b["model"], float(b["threshold"]), music_test, audio)
                mres[old] = (sum(r["fired"] for r in rr), sorted({r["category"] for r in rr if r["fired"]}))
        rr, _, _ = evaluate_clips(model, thr, music_test, audio)
        mres[VERSION] = (sum(r["fired"] for r in rr), sorted({r["category"] for r in rr if r["fired"]}))
        metrics["music_test"] = {k: dict(fired=v[0], clips=len(music_test), tracks=v[1]) for k, v in mres.items()}
        json.dump(metrics, open(f"{RES}/ml_metrics.json", "w"), indent=1)
        v3m = json.load(open(f"{RES}/ml_metrics_v3.json")) if os.path.exists(f"{RES}/ml_metrics_v3.json") else None
        L.append("## 5c. v4: music negatives\n")
        L.append("The brief requires music among the unseen negatives. None of the original datasets has music, so "
                 f"{len(music_test)} excerpts of 11 openly licensed recordings were added **to the test set only**. "
                 "v3 raised an alert on many of them, mostly sustained melodic instruments and singing, whose stable "
                 "harmonic pitch looks like a cry. v4 adds "
                 f"{N_SYNTH_MUSIC} **synthetic** melodies (8 timbres, scales, bass, reverb) to the training negatives. "
                 "The real recordings stay unseen, so the music result below measures generalisation from synthetic to "
                 "real music.\n")
        L.append("| | " + " | ".join(mres) + " |\n|---|" + "---:|" * len(mres))
        L.append("| real music clips that raised an alert | " + " | ".join(f"{v[0]}/{len(music_test)}" for v in mres.values()) + " |")
        L.append("| tracks with at least one alert | " + " | ".join(", ".join(t.split(":")[1] for t in v[1]) or "none" for v in mres.values()) + " |")
        nm = [c for c in test if c["source"] != "music"]          # the identical v3 test set (no music)
        cmp_ = {}
        for tag, mpath in (("v3", "/ml/models/cry_model_v3.joblib"), (VERSION, None)):
            if mpath and not os.path.exists(mpath):
                continue
            b = joblib.load(mpath) if mpath else {"model": model, "threshold": thr}
            rr, yw_, pw_ = evaluate_clips(b["model"], float(b["threshold"]), nm, audio)
            fr, _, _ = evaluate_clips(b["model"], float(b["threshold"]), fresh, audio)
            cr, ng = [r for r in rr if r["label"] == 1], [r for r in rr if r["label"] == 0]
            cmp_[tag] = dict(thr=round(float(b["threshold"]), 3),
                             win_f1=prf(yw_, (pw_ >= float(b["threshold"])).astype(int))["f1"],
                             recall=f"{sum(r['fired'] for r in cr)}/{len(cr)}", fp=f"{sum(r['fired'] for r in ng)}/{len(ng)}",
                             fresh=f"{sum(r['fired'] for r in fr)}/{len(fr)}")
        metrics["v3_vs_v4_same_test"] = cmp_
        json.dump(metrics, open(f"{RES}/ml_metrics.json", "w"), indent=1)
        L.append("\nSame offline test set as v3 (section 4 without the music clips), both models evaluated in this run:\n")
        L.append("| Metric | " + " | ".join(cmp_) + " |\n|---|" + "---:|" * len(cmp_))
        for lab, k in (("threshold", "thr"), ("window F1", "win_f1"), ("cry clips alerted (episode recall)", "recall"),
                       ("non-cry clips alerted (false alarms)", "fp"), ("fresh-negative false alarms", "fresh")):
            L.append(f"| {lab} | " + " | ".join(str(v[k]) for v in cmp_.values()) + " |")
        L.append("")
    L.append("## 6. Limitations\n")
    L.append("- The training cries are public recordings (phone and freesound). The live microphone, the room acoustics "
             "and the distance to the baby differ from them. Real-room behaviour is reported separately (section 7).\n"
             "- donateacry is mostly `hungry` cries and the ESC-50 `crying_baby` class is small (40 clips), so the training data is "
             "not diverse. ESC-50 clips come from freesound uploads of varying quality.\n"
             "- Animal vocalisations, laughing and some speech remain the main false-alarm risk (section 4.3). The 2-of-3 rule and the "
             "per-episode cooldown limit how often a parent gets a repeat alert.\n"
             "- Music: sustained melodic instruments and singing are the hardest negatives (section 5c). Synthetic "
             "training melodies reduce but do not remove this, and only 11 real recordings were available for testing.\n"
             "- Band-limiting to 4 kHz removes upper harmonics. This keeps the data sources consistent but may reduce accuracy.\n"
             "- This is an educational prototype. It is **not** a medical or safety device.\n")
    L.append("## 7. Live / hardware evaluation\n\nSee `docs/results/m5_live_audio.md` for the live microphone tests in the real room.\n")
    open(f"{RES}/ml_eval.md", "w").write("\n".join(L) + "\n")
    print(f"done in {time.time() - t_start:.0f}s; model {size_kb:.0f} KB -> {OUT_MODEL}")


if __name__ == "__main__":
    main()
