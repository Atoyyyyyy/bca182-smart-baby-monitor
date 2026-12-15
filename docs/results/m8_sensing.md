# M8: Onboard sensing under controlled changes

Run 2026-12-15 19:10:30–19:13:15 (local time). Renato did each step by hand next to the board. The data are the
board's own 5 s telemetry as stored by the backend ([`m8/sensing_readings.csv`](m8/sensing_readings.csv)) and the
board's serial log ([`m8/sensing_serial.txt`](m8/sensing_serial.txt)). Room: about 32 °C and 75 % RH, no air
conditioning. No reference thermometer was available, so the checks are about **response and direction**, not
absolute accuracy (AHT21 datasheet: ±0.3 °C, ±2 % RH typical).

| Step (time) | Sensor | Before | During (peak) | After | Device event |
|---|---|---:|---:|---:|---|
| Baseline 19:10:20–19:10:40 | AHT21 / AP3216C / ICM-20608 | 31.9 °C, 74.6 % RH, 8.8 lx, prox 4, tilt 3.2° | – | – | – (TEMP_HIGH and RH_HIGH warnings already active: room > 28 °C and > 70 %) |
| Breath + warm hands 19:10:45–19:11:10 | AHT21 temperature | 31.99 °C | **33.66 °C** (+1.7 °C) | 32.5 °C after 25 s | – |
| | AHT21 humidity | 74.6 % | **97.5 %** (+23 points) | 75.8 % about 60 s later | – |
| Hands/paper over the front 19:10:45–19:11:15 | AP3216C light | 8.8 lx | **0.0 lx** | 7.4 lx | – |
| | AP3216C proximity (raw 0–1023) | 4 | 46–104 at ~1 cm, **1023** when touching (19:12:15) | 0–7 | no `obstructed` (see below) |
| Phone flashlight 19:11:20–19:11:30 | AP3216C light | 1.8 lx | **968 lx** | 61 lx | – |
| Tilt 19:11:35–19:11:45 | ICM-20608 tilt vs. boot reference | 3.0° | **36.0°** | 2.7° | `DEVICE_TILTED` alert at 32.6° (limit 30°), `cleared` at 21.3°; ACK key pressed |

**Findings**

- All five measured quantities follow the controlled change in the expected direction within one telemetry
  period (5 s), and recover when the stimulus is removed. Temperature recovers slowly, which is expected for
  the sensor's thermal mass on the PCB.
- The tilt alarm uses hysteresis: on at > 30°, off only below 25° (5° hysteresis; it cleared at 21.3°),
  so a board resting near the limit doesn't toggle.
- **Obstruction threshold is too strict for a hand at 1 cm.** `PROX_OBSTRUCT` is 800 raw counts for 10 s. A palm
  at about 1 cm gives only 46–104 counts; the sensor saturates (1023) only when it is touched. The alarm is
  therefore effectively "something lying on the sensor", for example a blanket. Recorded as a limitation;
  tuning it needs measurements with real fabrics, which we didn't have time for.
- A false `CRY` alert (p = 0.77) occurred at 19:12:52 while the board was being handled and breathed on. The
  microphone is millimetres from the hands, and handling noise is outside the training data. It was acknowledged
  with the board's ACK key, which the serial log shows.
