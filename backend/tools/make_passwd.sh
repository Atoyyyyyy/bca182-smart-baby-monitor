#!/usr/bin/env bash
# Generates mosquitto/config/passwd (gitignored) from backend/.env using the broker image.
set -euo pipefail
cd "$(dirname "$0")/.."
set -a; . ./.env; set +a
IMG=eclipse-mosquitto:2.0.20
: > mosquitto/config/passwd
docker run --rm -v "$(pwd -W 2>/dev/null || pwd)/mosquitto/config:/m" $IMG sh -c "
  mosquitto_passwd -b /m/passwd backend '$MQTT_BACKEND_PASSWORD' &&
  mosquitto_passwd -b /m/passwd spark01 '$MQTT_DEVICE_PASSWORD' &&
  mosquitto_passwd -b /m/passwd audionode '$MQTT_AUDIONODE_PASSWORD' &&
  chmod 0700 /m/passwd"
echo "passwd written for users: backend spark01 audionode"
