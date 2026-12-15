#!/usr/bin/env bash
# Timed demo for the video (~4.5 min). The laptop speaks each cue (Windows speech), plays held-out cry clips and
# stops/starts the MQTT broker, so one person can film and follow along.
# Usage (Git Bash, from backend/):  bash tools/demo_run.sh
set -uo pipefail
cd "$(dirname "$0")/.."
ROOT=$(cd .. && pwd)
CRY1=$(cygpath -w "$ROOT/ml/data/esc50/audio/5-198411-A-20.wav")
CRY2=$(cygpath -w "$ROOT/ml/data/esc50/audio/5-198411-B-20.wav")
CRY3=$(cygpath -w "$ROOT/ml/data/esc50/audio/5-151085-A-20.wav")
say()  { local t; t=$(printf '%s' "$*" | sed "s/'/''/g")   # double ' for the PowerShell single-quoted string
         echo "$(date +%T)  $*"; powershell -NoProfile -Command "Add-Type -AssemblyName System.Speech; \$s=New-Object System.Speech.Synthesis.SpeechSynthesizer; \$s.Rate=0; \$s.Speak('$t')"; }
play() { echo "$(date +%T)  [playing $(basename "$1")]"; powershell -NoProfile -Command "(New-Object Media.SoundPlayer '$1').PlaySync()"; }
wait_s() { sleep "$1"; }

say "Demo starts. Step one. Introduce the team and show the board's screen and the phone dashboard."
wait_s 25
say "Step two, sensors. Breathe on the board for a few seconds and watch temperature and humidity rise."
wait_s 20
say "Now tilt the board more than thirty degrees. The monitor beeps and shows a tilt alarm."
wait_s 12
say "Lay it flat again and press the LEFT key to acknowledge on the board."
wait_s 12
say "Step three, baby cry. Playing a crying sound now."
play "$CRY1"; play "$CRY2"
wait_s 4
say "The board shows crying and beeps. Show the phone notification to the camera, then tap acknowledge on the phone."
wait_s 25
say "The board stops beeping. Now open the History tab on the phone and show the cry event."
wait_s 20
say "Step four, server outage. I am switching the server off for about one minute."
docker compose stop mosquitto > /dev/null 2>&1
wait_s 30
say "The board shows the network fault, and the phone shows monitor offline and stale. Show both to the camera."
wait_s 12
say "A crying sound during the outage."
play "$CRY3"
wait_s 3
say "Without the server the board shows loud sound offline, never cry. The event is queued on the board."
wait_s 8
say "Switching the server back on."
docker compose start mosquitto > /dev/null 2>&1
wait_s 20
say "Reconnected. The phone shows online again and receives the queued loud sound event. Show it to the camera."
wait_s 18
say "Step five. Press DOWN for the self test, then RIGHT to mute alarms for five minutes."
wait_s 15
say "End of demo. Thank you."
echo "$(date +%T)  done"
