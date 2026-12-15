"""Device simulator: publishes realistic telemetry/heartbeats (and optional events) as spark01.
Lets the backend and Android app be developed/tested before (or without) the real board.

Run inside the api container:
  docker compose run --rm api python tools/simulate_device.py --minutes 5 [--hot] [--event FAULT]
"""
import argparse
import json
import math
import os
import random
import time

import paho.mqtt.client as mqtt

p = argparse.ArgumentParser()
p.add_argument("--minutes", type=float, default=5)
p.add_argument("--hot", action="store_true", help="drift temperature above the alarm threshold")
p.add_argument("--event", help="publish one device event of this type and exit")
a = p.parse_args()

dev = os.getenv("DEVICE_ID", "spark01")
c = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id=f"{dev}-sim")
c.username_pw_set(dev, os.getenv("MQTT_DEVICE_PASSWORD"))
c.will_set(f"babymon/{dev}/status", "offline", qos=1, retain=True)
c.connect(os.getenv("MQTT_HOST", "mosquitto"), int(os.getenv("MQTT_PORT", "1883")))
c.loop_start()
c.publish(f"babymon/{dev}/status", "online", qos=1, retain=True)

if a.event:
    c.publish(f"babymon/{dev}/event", json.dumps({"type": a.event, "detail": "simulated", "ts": int(time.time() * 1000)}), qos=1)
    time.sleep(1)
    raise SystemExit(0)

t0 = time.time()
up = 0
while time.time() - t0 < a.minutes * 60:
    k = (time.time() - t0) / 60
    temp = 26.0 + (3.5 * min(k, 1.0) if a.hot else 0.6 * math.sin(k)) + random.uniform(-0.1, 0.1)
    d = {"ts": int(time.time() * 1000), "uptime_s": up, "t_c": round(temp, 2), "rh": round(55 + 3 * math.sin(k / 2), 1),
         "lux": random.randint(80, 120), "prox": random.randint(0, 15), "ax": 0.01, "ay": -0.02, "az": 0.99,
         "tilt_deg": 1.2, "moved": 0, "rssi": random.randint(-60, -50), "heap_free": 40000, "sim": True}
    c.publish(f"babymon/{dev}/telemetry", json.dumps(d))
    c.publish(f"babymon/{dev}/heartbeat", json.dumps({"uptime_s": up, "heap_free": 40000, "rssi": d["rssi"], "sim": True}))
    print("telemetry", d["t_c"], d["rh"])
    time.sleep(5)
    up += 5
c.publish(f"babymon/{dev}/status", "offline", qos=1, retain=True)
time.sleep(0.5)
