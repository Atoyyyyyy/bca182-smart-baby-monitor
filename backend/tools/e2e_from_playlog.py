"""End-to-end cry-alert latency per trial: sound played -> board capture -> backend alert -> phone notification.

    python backend/tools/e2e_from_playlog.py --token $API_TOKEN ml/data/device/play_<tag>.csv \
        --csv docs/results/e2e_latency.csv --md docs/results/e2e_latency.md

Clocks: sound start = play-log t0 + 0.6 s (PowerShell SoundPlayer start-up, measured) on the laptop clock;
capture_ms = board SNTP time of the 1 s window that confirmed the alert; notified_ms = backend clock when the
CRY event was emitted (WebSocket push + cmd to the board); app_rx_ms = phone receive time, converted to the
server clock by the app (offset measured on every API call). Laptop and backend share one clock.
"""
import argparse
import csv
import json
import statistics
import urllib.request

p = argparse.ArgumentParser()
p.add_argument("playlog")
p.add_argument("--token", required=True)
p.add_argument("--api", default="http://localhost:8088")
p.add_argument("--csv", required=True)
p.add_argument("--md", required=True)
p.add_argument("--play-delay-ms", type=int, default=600)
a = p.parse_args()

plays = [r for r in csv.DictReader(open(a.playlog)) if r["source"] != "room"]
t_first = min(int(r["t0_ms"]) for r in plays)
req = urllib.request.Request(f"{a.api}/api/events?type=CRY&since_ms={t_first - 1000}&limit=500",
                             headers={"Authorization": f"Bearer {a.token}"})
events = sorted(json.load(urllib.request.urlopen(req, timeout=10)), key=lambda e: e["notified_ms"] or e["ts_ms"])

rows = []
for i, r in enumerate(plays):
    t0 = int(r["t0_ms"]) + a.play_delay_ms
    t_next = int(plays[i + 1]["t0_ms"]) if i + 1 < len(plays) else t0 + 20000
    ev = next((e for e in events if t0 <= (e["notified_ms"] or e["ts_ms"]) < t_next), None)
    row = dict(trial=i + 1, clip=r["clip"], label=r["label"], category=r["category"], sound_start_ms=t0,
               event_id=ev["id"] if ev else "", capture_ms=ev["capture_ms"] if ev else "",
               backend_alert_ms=ev["notified_ms"] if ev else "", phone_rx_ms=(ev or {}).get("app_rx_ms") or "",
               sound_to_alert_ms="", alert_to_phone_ms="", sound_to_phone_ms="",
               alerted="Y" if ev else "N", phone_delivered="Y" if ev and ev.get("app_rx_ms") else ("N" if ev else ""))
    if ev:
        row["sound_to_alert_ms"] = ev["notified_ms"] - t0
        if ev.get("app_rx_ms"):
            row["alert_to_phone_ms"] = ev["app_rx_ms"] - ev["notified_ms"]
            row["sound_to_phone_ms"] = ev["app_rx_ms"] - t0
    rows.append(row)

with open(a.csv, "w", newline="") as fh:
    w = csv.DictWriter(fh, fieldnames=list(rows[0].keys()), lineterminator="\n")
    w.writeheader()
    w.writerows(rows)

cry = [r for r in rows if r["label"] == "1"]
trials = [r for r in cry if r["phone_delivered"] == "Y"]


def st(v):
    v = sorted(v)
    return f"median **{statistics.median(v) / 1000:.2f} s**, min {v[0] / 1000:.2f} s, max {v[-1] / 1000:.2f} s" if v else "-"


L = ["# End-to-end alert latency: sound -> board -> backend -> phone\n",
     f"Source: play log `{a.playlog.split('/')[-1]}` + `/api/events`. Per-trial data: `e2e_latency.csv`. "
     "A trial is one held-out **cry** clip played through the laptop speaker 10-15 cm from the board. The phone "
     "(Android 10, same Wi-Fi) ran the app's foreground WebSocket service.\n",
     f"- Cry trials: **{len(cry)}**, alert raised: **{sum(r['alerted'] == 'Y' for r in cry)}**, "
     f"delivered to the phone: **{len(trials)}**",
     f"- Sound start -> backend alert: {st([r['sound_to_alert_ms'] for r in cry if r['alerted'] == 'Y'])}",
     f"- Backend alert -> phone notification: {st([r['alert_to_phone_ms'] for r in trials])}",
     f"- **Sound start -> phone notification**: {st([r['sound_to_phone_ms'] for r in trials])}",
     f"- Non-cry clips that raised an alert (false alarms): {sum(r['alerted'] == 'Y' for r in rows if r['label'] == '0')}"
     f"/{sum(r['label'] == '0' for r in rows)}\n",
     "Most of the latency is by design: the board sends 1 s windows and the 2-of-3 rule needs two cry windows, "
     "so about 2 s of crying must be heard before an alert can exist. Upload (~25 ms), inference (~7 ms) and the "
     "WebSocket push to the phone are small by comparison.\n",
     "| Trial | Clip | Sound -> alert (s) | Alert -> phone (ms) | Sound -> phone (s) | Delivered |",
     "|---:|---|---:|---:|---:|:---:|"]
for r in cry:
    L.append(f"| {r['trial']} | {r['clip']} | {r['sound_to_alert_ms'] / 1000 if r['sound_to_alert_ms'] != '' else '-'} | "
             f"{r['alert_to_phone_ms'] if r['alert_to_phone_ms'] != '' else '-'} | "
             f"{r['sound_to_phone_ms'] / 1000 if r['sound_to_phone_ms'] != '' else '-'} | "
             f"{r['phone_delivered'] or 'no alert'} |")
open(a.md, "w", newline="\n").write("\n".join(L) + "\n")
print("\n".join(L[2:8]))
