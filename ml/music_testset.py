"""Music negatives for the held-out test set (brief: unseen non-cry clips must include speech, MUSIC, household
noise and silence). ESC-50, FSDD and donateacry contain no music, so this adds 11 openly licensed recordings from
the librosa example-data collection (https://github.com/librosa/data, per-file licences in ml/data/music/raw/*.txt).

Music is TEST-ONLY: it was never used for training, feature design or threshold selection, so this is a true
generalisation check of the deployed model.

    bash ml/fetch_data.sh                      # downloads ml/data/music/raw/*.ogg + licence files
    docker compose --profile ml run --rm trainer sh -c "pip install -q soundfile==0.12.1 && python /ml/music_testset.py"

Writes: ml/data/music/wav/music_<track>_<k>.wav (5 s mono excerpts), adds them to docs/results/ml_dataset_split.csv
(split=test, label=0, source=music), and reports to docs/results/ml_eval_music.md / ml_metrics_music.json.
"""
from __future__ import annotations

import csv
import glob
import json
import os

import joblib
import numpy as np
import scipy.io.wavfile as wavfile

import train as T                       # same loading, windowing, gating and 2-of-3 rule as the main evaluation

RAW = f"{T.DATA}/music/raw"
WAV = f"{T.DATA}/music/wav"
EXCERPT_S = 5.0                         # same length as the ESC-50 clips
POSITIONS = (0.15, 0.45, 0.75)          # up to 3 non-overlapping excerpts per track
GENRE = {"vibeace": "jazz/lounge", "choice": "drum and bass", "nutcracker": "classical, celesta (music-box like)",
         "brahms": "string orchestra", "trumpet": "solo jazz trumpet", "fishin": "folk song with female vocals",
         "sweetwaltz": "waltz", "pistachio": "ragtime piano", "drese": "chorale, 5 instruments",
         "drese2": "chorale, solo trumpet", "snare": "snare drum, accelerating"}


def make_excerpts():
    import soundfile as sf              # only needed to decode the OGG sources
    os.makedirs(WAV, exist_ok=True)
    out = []
    for src in sorted(glob.glob(f"{RAW}/*.ogg")):
        track = os.path.basename(src)[:-4]
        x, sr = sf.read(src, dtype="float32", always_2d=True)
        x = x.mean(axis=1)
        n = int(EXCERPT_S * sr)
        starts = []
        for pos in POSITIONS:
            s = int(pos * len(x))
            s = min(s, len(x) - n)
            if s >= 0 and all(abs(s - t) >= n for t in starts):
                starts.append(s)
        if not starts:                  # shorter than one excerpt: take the whole track
            starts = [0]
        for k, s in enumerate(starts):
            seg = x[s:s + n]
            peak = float(np.abs(seg).max()) or 1.0
            seg = seg / peak * 0.89     # -1 dBFS peak, like the other clips (playback level is set by the speaker)
            name = f"music_{track}_{k}.wav"
            wavfile.write(f"{WAV}/{name}", sr, (seg * 32767).astype(np.int16))
            out.append(name)
        print(f"{track}: {len(x) / sr:.1f} s @ {sr} Hz -> {len(starts)} excerpt(s)")
    return out


def music_clips():
    return [dict(id=os.path.basename(p), paths=[p], label=0, source="music",
                 category=os.path.basename(p)[6:].rsplit("_", 1)[0], group=f"music:{os.path.basename(p)[6:].rsplit('_', 1)[0]}",
                 split="test") for p in sorted(glob.glob(f"{WAV}/music_*.wav"))]


def main():
    if not glob.glob(f"{WAV}/music_*.wav"):
        make_excerpts()
    clips = music_clips()
    audio = {c["id"]: T.load_clip(c) for c in clips}

    # add to the dataset split list (idempotent) so the over-the-air test can play them
    split_csv = f"{T.RES}/ml_dataset_split.csv"
    rows = list(csv.DictReader(open(split_csv)))
    have = {r["clip"] for r in rows}
    with open(split_csv, "a", newline="") as fh:
        w = csv.writer(fh, lineterminator="\n")
        for c in clips:
            if c["id"] not in have:
                w.writerow([c["id"], c["split"], c["label"], c["source"], c["category"], c["group"]])

    models = {}
    for tag, path in (("v4 (deployed)", T.OUT_MODEL), ("v3", "/ml/models/cry_model_v3.joblib"),
                      ("v2", "/ml/models/cry_model_v2.joblib")):
        if os.path.exists(path):
            b = joblib.load(path)
            models[tag] = (b["model"], float(b["threshold"]))

    res = {}
    for tag, (model, thr) in models.items():
        per_clip, yw, pw = T.evaluate_clips(model, thr, clips, audio)
        res[tag] = dict(threshold=round(thr, 3), clips=len(per_clip), fired=sum(r["fired"] for r in per_clip),
                        windows=int(len(pw)), windows_above=int((pw >= thr).sum()),
                        tracks_fired=sorted({r["category"] for r in per_clip if r["fired"]}), per_clip=per_clip)
        print(f"{tag}: {res[tag]['fired']}/{len(per_clip)} music clips raised an alert; "
              f"{res[tag]['windows_above']}/{len(pw)} windows >= {thr:.3f}")

    json.dump(res, open(f"{T.RES}/ml_metrics_music.json", "w"), indent=1)
    v3 = res[next(iter(res))]            # the deployed model (listed first)
    L = ["# ML evaluation: music negatives (test-only)\n",
         "The brief asks for unseen non-cry clips covering speech, **music**, household noise and silence. ESC-50, "
         "FSDD and donateacry contain no music, so this set adds **11 openly licensed music recordings** "
         f"(**{len(clips)} clips** of {EXCERPT_S:.0f} s, up to 3 non-overlapping excerpts per track). They were "
         "**never used for training, feature design or threshold selection**. The evaluation uses exactly the "
         "deployed pipeline: 8 kHz, 1 s windows, silence gate, the model's threshold and the 2-of-3 alert rule.\n",
         "## Result\n",
         "| Model | Threshold | Music clips that raised an alert | Windows at/above threshold |",
         "|---|---:|---:|---:|"]
    for tag, r in res.items():
        L.append(f"| {tag} | {r['threshold']} | **{r['fired']}/{r['clips']}** | {r['windows_above']}/{r['windows']} |")
    L += ["", f"## Per clip ({next(iter(res))})\n", "| Clip | Track | Style | Max p | Alert |", "|---|---|---|---:|:---:|"]
    for r in v3["per_clip"]:
        L.append(f"| {r['clip']} | {r['category']} | {GENRE.get(r['category'], '')} | {r['max_p']} | "
                 f"{'**yes**' if r['fired'] else 'no'} |")
    L += ["", "## Sources and licences\n", "| Track | Licence / attribution (from the source's licence file) |",
          "|---|---|"]
    for t in sorted({c["category"] for c in clips}):
        txt = open(f"{RAW}/{t}.txt", encoding="utf-8", errors="replace").read().strip().replace("\n", " ").replace("|", "/")
        L.append(f"| {t} | {' '.join(txt.split())[:220]} |")
    L.append("\nRecordings are downloaded by `ml/fetch_data.sh` into the git-ignored `ml/data/music/` and are not "
             "redistributed in this repository.\n")
    open(f"{T.RES}/ml_eval_music.md", "w", newline="\n").write("\n".join(L))
    print("wrote ml_eval_music.md")


if __name__ == "__main__":
    main()
