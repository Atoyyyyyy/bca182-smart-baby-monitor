"""Live end-to-end cry test through the real hardware.

Plays HELD-OUT test clips (split=test in docs/results/ml_dataset_split.csv, never used for training)
through the laptop speaker next to the RT-Spark. The board's onboard ES8388 microphone captures them
and streams 1 s windows over Wi-Fi/MQTT, and the backend classifies them. Results are read back from
the REST API. Each detected CRY alert is acknowledged through the API (like a parent would), which
resets the cooldown for the next clip.

Host-only, standard library (Windows: playback via PowerShell Media.SoundPlayer):
  python backend/tools/live_audio_test.py --token <API_TOKEN> --out docs/results/m5_live_audio.md
Calibration recording (training-split clips plus a room-noise segment; ml/record_device.py must be running):
  python backend/tools/live_audio_test.py --token <API_TOKEN> --split train --n-cry 24 --n-neg 24 --room-seconds 60 --tag cal1
Every run writes ml/data/device/play_<tag>.csv (clip, label, split, group, play start/end) so ml/train.py can label
the windows recorded through the board.
"""
import argparse
import csv
import json
import os
import random
import statistics
import subprocess
import tempfile
import time
import urllib.request
import wave

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
DATA = os.path.join(ROOT, "ml", "data")

p = argparse.ArgumentParser()
p.add_argument("--api", default="http://localhost:8088")
p.add_argument("--token", required=True)
p.add_argument("--out", default=os.path.join(ROOT, "docs", "results", "m5_live_audio.md"))
p.add_argument("--n-cry", type=int, default=10)
p.add_argument("--n-neg", type=int, default=10)
p.add_argument("--n-music", type=int, default=0, help="how many of the negatives are music clips (one per track)")
p.add_argument("--settle", type=float, default=4.0, help="seconds of silence after each clip")
p.add_argument("--seed", type=int, default=7)
p.add_argument("--split", choices=["test", "train"], default="test")
p.add_argument("--tag", default=None)
p.add_argument("--room-seconds", type=int, default=0, help="log a room/fan-noise (non-cry) segment first")
a = p.parse_args()


def api(method, path, body=None):
    req = urllib.request.Request(a.api + path, method=method,
                                 data=json.dumps(body).encode() if body is not None else None,
                                 headers={"Authorization": f"Bearer {a.token}", "Content-Type": "application/json"})
    with urllib.request.urlopen(req, timeout=10) as r:
        return json.loads(r.read())


def now_ms():
    return int(time.time() * 1000)


def play(path):
    subprocess.run(["powershell", "-NoProfile", "-Command", f"(New-Object Media.SoundPlayer '{path}').PlaySync()"],
                   check=True)


def path_of(row):
    if row["source"] == "esc50":
        return os.path.join(DATA, "esc50", "audio", row["clip"])
    if row["source"] == "donateacry":
        folder = row["category"].replace("cry_", "")
        return os.path.join(DATA, "donateacry", "repo", "donateacry_corpus_cleaned_and_updated_data", folder, row["clip"])
    if row["source"] == "music":
        return os.path.join(DATA, "music", "wav", row["clip"])
    if row["source"] == "fsdd":                      # rebuild the 6-utterance speech sequence
        _, spk, start = row["clip"].split("_")
        rec = os.path.join(DATA, "fsdd", "repo", "recordings")
        files = sorted((int(f[:-4].split("_")[2]), int(f.split("_")[0]), f) for f in os.listdir(rec) if f"_{spk}_" in f)
        seq = [f for _, _, f in files][int(start):int(start) + 6]
        out = os.path.join(tempfile.gettempdir(), f"live_{row['clip']}.wav")
        with wave.open(out, "wb") as w:
            for i, f in enumerate(seq):
                with wave.open(os.path.join(rec, f)) as r:
                    if i == 0:
                        w.setparams(r.getparams())
                    w.writeframes(r.readframes(r.getnframes()) + b"\0\0" * 640)
        return out
    return None


rows = [r for r in csv.DictReader(open(os.path.join(ROOT, "docs", "results", "ml_dataset_split.csv"))) if r["split"] == a.split]
rng = random.Random(a.seed)
cry = [r for r in rows if r["label"] == "1"]
esc_pool = [r for r in cry if r["source"] == "esc50"]           # ESC-50 fold 5 has only 8 cry clips
esc = rng.sample(esc_pool, min(len(esc_pool), a.n_cry // 2))
dac = rng.sample([r for r in cry if r["source"] == "donateacry"], a.n_cry - len(esc))
neg_pool = [r for r in rows if r["label"] == "0" and r["source"] in ("esc50", "fsdd")]
hard = ["laughing", "dog", "cat", "adult_speech", "rooster", "door_wood_knock", "clapping", "keyboard_typing",
        "coughing", "footsteps", "vacuum_cleaner", "crow", "sneezing", "rain", "hen", "siren", "breathing", "snoring",
        "crying_baby_none", "church_bells", "glass_breaking", "can_opening", "pig", "cow", "sheep", "insects"]
neg, k = [], 0
music = [r for r in rows if r["source"] == "music"]
for trk in rng.sample(sorted({r["category"] for r in music}), min(a.n_music, len({r["category"] for r in music}))):
    neg.append(rng.choice([r for r in music if r["category"] == trk]))
while len(neg) < a.n_neg and k < 5:                  # round-robin over the hard categories
    for cat in hard:
        cand = [r for r in neg_pool if r["category"] == cat and r not in neg]
        if cand and len(neg) < a.n_neg:
            neg.append(rng.choice(cand))
    k += 1
plan = dac + esc + neg
rng.shuffle(plan)

tag = a.tag or f"{a.split}_{time.strftime('%H%M')}"
log_path = os.path.join(DATA, "device", f"play_{tag}.csv")
os.makedirs(os.path.dirname(log_path), exist_ok=True)
logf = open(log_path, "w", newline="")
logw = csv.writer(logf)
logw.writerow(["clip", "split", "label", "source", "category", "group", "t0_ms", "t_end_ms"])

print(f"health: {api('GET', '/api/health')}")
for e in api("GET", "/api/events?type=CRY&limit=50"):  # a stale un-acked alert would put the engine in cooldown
    if not e.get("ack_ms"):
        api("POST", f"/api/events/{e['id']}/ack", {"by": "live-test"})
if a.room_seconds:
    print(f"room-noise segment: {a.room_seconds} s (fan on / normal room)")
    t0 = now_ms()
    time.sleep(a.room_seconds)
    logw.writerow(["room_" + tag, a.split, 0, "room", "room_noise", "room:" + tag, t0, now_ms()])
    logf.flush()
    time.sleep(3)
    for e in api("GET", "/api/events?type=CRY&limit=50"):
        if not e.get("ack_ms"):
            api("POST", f"/api/events/{e['id']}/ack", {"by": "live-test"})
results = []
for i, r in enumerate(plan, 1):
    f = path_of(r)
    t0 = now_ms()
    play(f)
    t_end = now_ms()
    logw.writerow([r["clip"], r["split"], r["label"], r["source"], r["category"], r["group"], t0, t_end])
    logf.flush()
    time.sleep(a.settle)
    t1 = now_ms()
    infs = [x for x in api("GET", f"/api/inferences?since_ms={t0}") if x["source"] == "device" and x["capture_ms"] <= t1]
    evs = [e for e in api("GET", f"/api/events?type=CRY&since_ms={t0 - 2000}") if e["notified_ms"] and e["notified_ms"] >= t0]
    fired = bool(evs)
    lat = (min(e["notified_ms"] for e in evs) - t0) if fired else None
    for e in evs:
        api("POST", f"/api/events/{e['id']}/ack", {"by": "live-test"})
    probs = [x["prob"] for x in infs]
    res = dict(n=i, clip=r["clip"], source=r["source"], category=r["category"], label=int(r["label"]),
               dur_s=round((t_end - t0) / 1000, 1), windows=len(probs), max_p=round(max(probs), 3) if probs else None,
               pos=sum(p >= 0.567 for p in probs), fired=fired, latency_ms=lat)
    results.append(res)
    print(f"{i:2d} {'CRY ' if res['label'] else 'neg '} {r['category']:<16} win={res['windows']} max_p={res['max_p']} "
          f"pos={res['pos']} fired={fired} lat={lat}")

logf.close()
print(f"play log -> {log_path}")
if a.split != "test":
    raise SystemExit(0)
cr = [x for x in results if x["label"] == 1]
ng = [x for x in results if x["label"] == 0]
tp = sum(x["fired"] for x in cr)
fp = sum(x["fired"] for x in ng)
lats = [x["latency_ms"] for x in cr if x["latency_ms"] is not None]
prec = tp / (tp + fp) if tp + fp else 0.0
rec = tp / len(cr) if cr else 0.0
f1 = 2 * prec * rec / (prec + rec) if prec + rec else 0.0
L = ["# Live hardware audio test (onboard microphone, end to end)\n",
     f"_Run {time.strftime('%Y-%m-%d %H:%M')} with `backend/tools/live_audio_test.py` (seed {a.seed})._\n",
     "**Setup:** held-out test clips (never used in training) were played through the laptop speaker 10-15 cm "
     "from the RT-Spark. Capture path: ES8388 onboard mic (8 kHz, +24 dB PGA), then I2S3 DMA, AudioTask, "
     "1 s windows over RW007 Wi-Fi as MQTT `babymon/spark01/audio`, then backend reassembly, features, "
     "HistGradientBoosting, and the 2-of-3 AlertEngine. A CRY alert was acknowledged through the API after each "
     "clip, the way a parent would, which reset the cooldown. "
     "The room had normal background noise (fan, street).\n",
     "## Summary\n",
     "| Metric | Value |\n|---|---:|",
     f"| Cry clips that raised a CRY alert (recall) | **{tp}/{len(cr)}** ({rec:.0%}) |",
     f"| Non-cry clips that raised a false alert | **{fp}/{len(ng)}** |",
     f"| Precision / F1 (episode) | {prec:.2f} / {f1:.2f} |",
     f"| Latency, sound onset to alert stored and pushed (median / max) | "
     f"{(statistics.median(lats) / 1000 if lats else float('nan')):.1f} s / {(max(lats) / 1000 if lats else float('nan')):.1f} s |",
     "\nLatency includes the 2 s that the 2-of-3 rule needs: it can only confirm after the second positive 1 s window.\n",
     "## Per clip\n",
     "| # | Truth | Category | Source | Length s | Windows | Positive windows | max p | Alert | Latency s |",
     "|---:|---|---|---|---:|---:|---:|---:|---|---:|"]
for x in results:
    L.append(f"| {x['n']} | {'cry' if x['label'] else 'non-cry'} | {x['category']} | {x['source']} | {x['dur_s']} | "
             f"{x['windows']} | {x['pos']} | {x['max_p']} | {'**CRY**' if x['fired'] else '-'} | "
             f"{(x['latency_ms'] / 1000) if x['latency_ms'] is not None else ''} |")
L.append("\n## Notes\n\n- Speaker-to-microphone playback adds room reverberation, laptop-speaker colouring and "
         "background noise, so this is harder than the offline test set.\n- Audio is processed in memory and "
         "discarded after inference. Only the probabilities above are stored.\n")
os.makedirs(os.path.dirname(a.out), exist_ok=True)
open(a.out, "w", encoding="utf-8").write("\n".join(L) + "\n")
json.dump(results, open(a.out.replace(".md", ".json"), "w"), indent=1)
print(f"\nrecall {tp}/{len(cr)}  false alarms {fp}/{len(ng)}  median latency {statistics.median(lats) if lats else None} ms -> {a.out}")
