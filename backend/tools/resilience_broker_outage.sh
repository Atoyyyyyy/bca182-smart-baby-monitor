#!/usr/bin/env bash
# Resilience test (M8): MQTT broker outage of OUTAGE_S seconds while the monitor is running.
# Expect: device -> offline (LCD "Net: ...", LED), loud sound during the outage -> local "LOUD SOUND (offline)"
# + LOUD_SOUND event queued in the RAM ring; backend -> DEVICE_OFFLINE alert (app notification);
# broker back -> device reconnects with backoff, flushes the queue; backend -> DEVICE_ONLINE.
# Usage (Git Bash, from backend/):  bash tools/resilience_broker_outage.sh <serial_log_out> [clip.wav]
set -euo pipefail
OUT=${1:?serial log path}
CLIP=${2:-}
OUTAGE_S=${OUTAGE_S:-60}
PY="$USERPROFILE/.platformio/penv/Scripts/python.exe"
CAP="${SERIAL_CAPTURE:?set SERIAL_CAPTURE to serial_capture.py}"
set -a; . ./.env; set +a
api() { curl -s -m 5 -H "Authorization: Bearer $API_TOKEN" "localhost:8088$1"; }
T0=$(date +%s%3N)
echo "t0_ms=$T0"
"$PY" -I "$CAP" COM3 $((OUTAGE_S + 75)) "$OUT" > /dev/null 2>&1 &
sleep 5
echo "$(date +%T) stopping broker"
docker compose stop mosquitto > /dev/null 2>&1
sleep 20
if [ -n "$CLIP" ]; then
  echo "$(date +%T) playing loud clip during the outage"
  powershell -NoProfile -Command "(New-Object Media.SoundPlayer '$CLIP').PlaySync()"
fi
sleep $((OUTAGE_S - 20 - 7))
echo "$(date +%T) starting broker"
docker compose start mosquitto > /dev/null 2>&1
sleep 60
wait || true
echo "--- events since t0 (API)"
api "/api/events?since_ms=$T0&limit=50" | python -I -c "
import json,sys
for e in reversed(json.load(sys.stdin)):
    print(e['id'], e['type'], e['severity'], e['ts_ms'], e['source'], (e['detail'] or '')[:70])"
