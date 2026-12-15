"""Export end-to-end alert latency (capture -> backend alert -> phone) to CSV + a markdown summary.

Run inside the api container (reads the live SQLite DB):
  docker compose exec -T api python - < tools/export_e2e.py > ../docs/results/e2e_latency.csv
The timestamps come from three clocks: device SNTP (capture_ms), backend (notified_ms) and phone (app_rx_ms).
All three are NTP-synchronised. The phone clock is checked separately in the report.
"""
import csv
import os
import sqlite3
import statistics
import sys

db = sqlite3.connect(os.getenv("DB_PATH", "/data/babymon.sqlite3"))
rows = db.execute(
    "SELECT id, type, severity, ts_ms, capture_ms, notified_ms, app_rx_ms, ack_ms, ack_by FROM events "
    "WHERE app_rx_ms IS NOT NULL ORDER BY id").fetchall()
w = csv.writer(sys.stdout)
w.writerow(["event_id", "type", "severity", "capture_ms", "notified_ms", "app_rx_ms", "ack_ms", "ack_by",
            "capture_to_backend_ms", "backend_to_phone_ms", "capture_to_phone_ms"])
c2p = []
for (i, t, sev, ts, cap, nt, rx, ack, by) in rows:
    cap = cap or ts
    a = nt - cap if nt and cap else ""
    b = rx - nt if rx and nt else ""
    c = rx - cap if rx and cap else ""
    if c != "":
        c2p.append(c)
    w.writerow([i, t, sev, cap, nt, rx, ack or "", by or "", a, b, c])
if c2p:
    print(f"# n={len(c2p)} median_capture_to_phone_ms={statistics.median(c2p):.0f} max={max(c2p)}", file=sys.stderr)
