"""Record the audio windows the RT-Spark streams over MQTT, for in-room calibration data.

Runs inside the trainer container (compose network, broker `mosquitto:1883`, user `backend`):
  docker compose --profile ml run --rm -e MQTT_BACKEND_PASSWORD trainer python /ml/record_device.py --seconds 1800

Every reassembled 1 s window is written to /ml/data/device/raw/<rx_ms>_<capture_ms>_<win_id>.wav (8 kHz PCM16,
exactly what the backend classifies). ml/data/ is git-ignored. Run it ONLY during a recording session
(the dataset clips are played through the laptop speaker, with fan noise if present). The production backend
never stores audio.
"""
import argparse
import os
import time
import wave

import numpy as np
import paho.mqtt.client as mqtt

from app.audio import Reassembler

p = argparse.ArgumentParser()
p.add_argument("--seconds", type=int, default=1800)
p.add_argument("--out", default="/ml/data/device/raw")
a = p.parse_args()
os.makedirs(a.out, exist_ok=True)
reasm = Reassembler()
n = 0


def on_message(cl, ud, msg):
    global n
    rx = int(time.time() * 1000)
    done = reasm.add(msg.topic.split("/")[1], msg.payload)
    if not done:
        return
    win_id, sr, cap, x = done
    pcm = (np.clip(x, -1, 1) * 32767).astype("<i2").tobytes()
    with wave.open(os.path.join(a.out, f"{rx}_{cap}_{win_id}.wav"), "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(sr)
        w.writeframes(pcm)
    n += 1
    if n % 20 == 0:
        print(f"{n} windows recorded", flush=True)


def on_connect(cl, ud, flags, rc, props=None):
    print("connected rc", rc, flush=True)
    cl.subscribe("babymon/+/audio", qos=0)


c = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id=f"recorder-{os.getpid()}")
c.username_pw_set("backend", os.environ["MQTT_BACKEND_PASSWORD"])
c.on_connect = on_connect
c.on_message = on_message
c.connect(os.getenv("MQTT_HOST", "mosquitto"), int(os.getenv("MQTT_PORT", "1883")), keepalive=30)
c.loop_start()
time.sleep(a.seconds)
c.loop_stop()
print(f"done: {n} windows, {reasm.dropped} dropped", flush=True)
