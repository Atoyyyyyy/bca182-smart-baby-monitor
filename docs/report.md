# Smart Baby Monitoring System: Project Report

BCA182 Embedded Systems Programming, Project 1. MSU-IIT, Department of Computer Applications.
**Team:** Renato G. Beroy, Sherie Grace L. Lupoz, Mary Grace V. Soronio. **Date:** 2026-12-15.
**Repository:** private GitHub repo `bca182-smart-baby-monitor`, final version tagged **`v1.0-submission`**.

> **Educational prototype only.** It is not a medical or safety-certified monitor and does not replace adult
> supervision. It does not detect breathing, infant movement or medical conditions. All tests use a desk
> fixture and prerecorded, licensed audio played from a laptop speaker.

## 1. Objective and result in one paragraph

The system watches a baby's room with the RT-Spark board's **own** sensors and microphone, raises local alarms
on the board, and notifies a caregiver's Android phone. The firmware is **STM32Cube HAL + FreeRTOS**, built
with PlatformIO (`framework = stm32cube`). No RT-Thread, Arduino or ESP-IDF code runs on the board. It measures
temperature, humidity, light, proximity and tilt. It captures audio from the onboard ES8388 codec and sends
**only energy-gated one-second windows** over the onboard RW007 Wi-Fi to a Docker backend. There a
cry/non-cry classifier (gradient-boosted trees on 117 spectral features) runs, a 2-of-3 confirmation rule decides,
the event is stored, and it is pushed to the phone and back to the board's buzzer and LCD. Audio is deleted
right after inference.

Headline results:

- Offline held-out test: 98/107 cries detected; 8/193 false alarms on non-cry clips, 8/31 on music.
- **Over the air through the board's microphone (20 + 20 held-out clips): 20/20 cries alerted**, 6/20 false
  alarms (3 of them music).
- **Cry sound to phone notification: median 2.75 s, worst 7.7 s**, 20/20 delivered.
- 10-minute soak: 0 audio overruns, 0 failed publishes, stack margins of at least 41 %.
- Watchdog and broker-outage recovery both verified.

## 2. Architecture

```
 RT-Spark (STM32F407ZGT6 @168 MHz, FreeRTOS 10.3.1)                       Laptop (Docker Compose)
 ┌──────────────────────────────────────────────────────────────┐        ┌──────────────────────────────┐
 │ AHT21  AP3216C  ICM-20608 ──soft-I2C──► SensorTask (100 ms)   │        │ Mosquitto 2 (auth + ACL)     │
 │                                           │ app queue          │  MQTT  │   │                          │
 │ ES8388 mic ─I2S3 DMA─(ISR notify)─► AudioTask (8 kHz, gate)   │ ◄────► │ FastAPI service              │
 │                                           │ 1 s window         │ Wi-Fi  │  · chunk reassembly          │
 │                                     AudioTxTask ──┐            │ RW007  │  · features + model (6.5 ms) │
 │ Keys ─► UiTask (50 ms) ◄── state ── EventMgrTask ─┤            │        │  · AlertEngine (2-of-3)      │
 │ LCD/LED/buzzer ◄┘        (rules, alarm FSM,       │            │        │  · SQLite, REST, WebSocket   │
 │                           offline ring of 32)     ▼            │        └──────────────┬───────────────┘
 │ NetTask (lwIP + MQTT + SNTP) ◄──► wifi_xfer (RW007 SPI2)      │                       │ HTTP + WS (token)
 │ HealthTask (1 s: IWDG check-ins; 10 s: metrics)               │                       ▼
 └──────────────────────────────────────────────────────────────┘          Android app (Kotlin/Compose)
                                                                            foreground service + notifications
```

**Data flow.** Sensors are read every 100 ms. The board evaluates the environment and safety rules itself
(hysteresis, persistence, faults), so local alarms work without the network. Telemetry is published every 5 s,
events as they happen (queued in RAM while offline). Audio windows that pass the adaptive energy gate go to the
backend as 16 × 1 KB MQTT messages. The backend classifies each window, applies the 2-of-3 rule, stores a
`CRY` event, pushes it to the app over WebSocket, and sends `{"type":"cry"}` back to the board, which rings
and shows "CRYING!". An acknowledgement from the app or from the board's ACK key reaches the other side
within about a second.

**Why this split.** The board does everything that must keep working offline: sensing, rules, local alarm,
queueing, the loud-sound fallback. The backend does what needs RAM and fast iteration: the classifier, storage,
history and phone notifications. §7.4 gives the measured justification for running inference on the backend.

## 3. Component inventory (onboard resources)

| Resource | Used? | How / why not |
|---|---|---|
| STM32F407ZGT6 (1 MB flash, 128 KB SRAM, 64 KB CCM) | **Yes** | 168 MHz from the 8 MHz HSE. Flash 10 % used, SRAM 81 %, CCM holds the FreeRTOS heap |
| ST-LINK V2-1 | **Yes** | Flash/debug (OpenOCD) and the virtual COM port (USART1, PA9/PA10) for logs |
| AHT21 temperature/humidity | **Yes** | Soft-I2C PE0/PE1, addr 0x38, trigger/fetch split so the 80 ms conversion never blocks |
| AP3216C light/proximity | **Yes** | Soft-I2C PF1/PF0, addr 0x1E. Lux on LCD; proximity detects an obstructed device |
| ICM-20608-G IMU | **Yes** | Same bus, addr 0x68 (WHO_AM_I 0xAF). Tilt vs. boot reference and motion flag ("device moved/tilted") |
| ES8388 codec + onboard microphone | **Yes** | Control over the sensor I2C bus (0x10), audio over I2S3 full duplex. Used instead of an external mic (§4) |
| RW007 Wi-Fi module | **Yes** | SPI2 (PB13/PC2/PC3), CS PF10, INT PG11, RST PG15. Host protocol ported to HAL + FreeRTOS, lwIP on top |
| 240×240 LCD (ST7789V3) | **Yes** | FSMC 8080 8-bit, Bank1 NE3. Status screen: readings, cry state, network, last sync, alarm banner |
| Bi-colour status LED | **Yes** | PF12 red, PF11 green (active-low). Patterns for normal / warning / alert / fault / offline |
| Buzzer | **Yes** | PB0 = TIM3_CH3 PWM. Distinct patterns for cry, safety, environment, fault |
| Keys | **Yes** | LEFT/UP = ACK, RIGHT = MUTE 5 min, DOWN = self-test (polled at 50 ms with debounce) |
| IWDG, TIM6, DWT, DMA1 | **Yes** | Watchdog with per-task check-ins; HAL timebase (SysTick belongs to FreeRTOS); cycle-accurate timing; audio DMA (Streams 2 and 5) |
| ES8388 DAC / speaker output | No | Monitoring is record-only. The DAC is powered down and muted |
| SPI flash (W25Qxx) | No | The 32-event RAM ring covers the outage cases we test. It shares SPI2 with the RW007, so writes would contend with Wi-Fi |
| TF card (SDIO) | No | No audio is stored (privacy), and readings are stored by the backend |
| RGB LED matrix (WS2812B) | No | LCD + LED + buzzer already give clear normal/alert/fault states (cut list item) |
| I2C EEPROM | No | Configuration is compile-time (`app_config.h`) and shown read-only in the app |
| RS-485, CAN, USB OTG, Ethernet header, spare ADC pins | No | No use case in a baby monitor |
| RTC (LSE) | No | SNTP time is kept in software (epoch ms on every message). Before the first sync, events carry uptime and the backend timestamps them on arrival |

## 4. External modules (BOM)

**None.** The brief allows external hardware only when the board can't do the job (C7). The board has a
microphone path: the ES8388's onboard microphone gives a clean signal at 8 kHz (about −43 dBFS room floor,
cries at −30…−10 dBFS at 10–15 cm). So no external microphone was added. The test setup uses equipment the team
already owns: the laptop (backend host and loudspeaker for the licensed test clips) and an Android 10 phone.

| Item | Qty | Purpose | Cost |
|---|---:|---|---:|
| RT-Spark board (incl. ES8388 mic, RW007, sensors, LCD) | 1 | the device | provided |
| Laptop | 1 | Docker backend + test-clip playback | owned |
| Android phone | 1 | caregiver app | owned |

## 5. Pin map

| Function | Pins | Peripheral / notes |
|---|---|---|
| Console | PA9 TX, PA10 RX | USART1 115200 8N1 → ST-LINK VCP (COM3) |
| Sensor bus (AP3216C, ICM-20608, ES8388) | PF1 SCL, PF0 SDA | software I2C, mutex-protected |
| AHT21 bus | PE0 SCL, PE1 SDA | software I2C |
| ES8388 audio | PB3 CK, PA15 WS, PB5 SD (TX), **PB4 I2S3ext_SD (RX, AF7)**, PC7 MCK | I2S3 full-duplex master, 8 kHz, 16-bit Philips. RX DMA1 Stream2 ch2, TX DMA1 Stream5 ch0 |
| RW007 Wi-Fi | PB13 SCK, PC2 MISO, PC3 MOSI, PF10 CS, PG11 INT (EXTI15_10), PG15 RST | SPI2 mode 0, 10.5 MHz |
| LCD | FSMC D0–D7 (PD14, PD15, PD0, PD1, PE7–PE10), NOE PD4, NWE PD5, NE3 PG10, RS PD13 (A18), RST PD3, backlight PF9 | ST7789V3 240×240 |
| Status LED | PF12 red, PF11 green | active-low; both on = yellow |
| Buzzer | PB0 | TIM3_CH3 PWM |
| Keys | PC0 LEFT, PC5 UP, PC4 RIGHT, PC1 DOWN | idle level sampled at boot |

The I2S3 pins were chosen from the STM32F407 alternate-function table and the vendor BSP's CubeMX file:
PC10–PC12 belong to SDIO and PA4 to the DAC header, so I2S3 uses PB3/PA15/PB5/PB4/PC7.

### 5.1 Board manifest

PlatformIO has no RT-Spark board, and we did not borrow a Nucleo or Discovery profile. The custom manifest
`firmware/boards/rt_spark_f407zg.json` (selected by `board = rt_spark_f407zg` in `platformio.ini`) describes
the real board:

| Field | Value | Checked against |
|---|---|---|
| MCU / core | `stm32f407zgt6`, Cortex-M4F | chip marking (photo §9.7) |
| Clock | `f_cpu` 168 MHz, `HSE_VALUE` 8 MHz | 8 MHz crystal on the board; PLL M=8, N=336, P=2 in `src/main.c` (falls back to HSI if the crystal fails); boot log reports `SYSCLK=168000000 Hz source=HSE 8MHz` |
| Memory | 1 MB flash, 128 KB main RAM; the extra 64 KB CCM holds the FreeRTOS heap (`ucHeap` in section `.ccmram`) | RM0090; boot log `heap=57344 B in CCM` |
| Upload / debug | `stlink` over the onboard ST-LINK (USB-DBG), OpenOCD target `stm32f4x` | every flash: `** Verified OK **` |
| Frameworks | `stm32cube`, `cmsis` (no Arduino) | `framework = stm32cube` |

The linker script is the STM32F407ZG default from the pinned framework, which already defines the `.ccmram`
section. The HAL configuration header (`include/stm32f4xx_hal_conf.h`, enabled with
`board_build.stm32cube.custom_config_header`), FreeRTOS 10.3.1 (`lib/FreeRTOS`) and lwIP (`lib/lwip`) are in the
repository. The build therefore depends only on the pinned platform `ststm32@20.0.0`.

## 6. Firmware design

### 6.1 FreeRTOS integration

- **Kernel:** FreeRTOS V10.3.1 from STM32CubeF4 1.28.3, port `GCC/ARM_CM4F`, `heap_4` with 56 KB in **CCM**.
  That leaves the DMA-capable SRAM for DMA buffers, lwIP and audio.
- **Interrupts and timebase:** SysTick, PendSV and SVC belong to the kernel; the HAL timebase moved to TIM6.
  NVIC priority group 4, `configMAX_SYSCALL_INTERRUPT_PRIORITY` 5. Every ISR that calls a `FromISR` API runs at
  priority 6 (audio DMA, RW007 EXTI). The vendor BSP used priority 0 for the audio DMA, which would be illegal
  with FreeRTOS.
- **Safety nets:** `configASSERT`, stack-overflow check method 2 and the malloc-failed hook are on.

### 6.2 Tasks

| Task | Prio | Trigger / period | Stack (words) | Peak use (soak) |
|---|---:|---|---:|---:|
| Tmr Svc | 6 | FreeRTOS software timers | 256 | 18 % |
| audio | 5 | DMA half/full ISR → task notification every 32 ms | 384 | 56 % |
| wifi_xfer | 4 | RW007 SPI transfers (EXTI data-ready or TX queue) | 512 | 13 % |
| eventmgr | 3 | app queue (sensor samples, cry/ack commands, keys) | 1024 | 55 % |
| net | 3 | lwIP (NO_SYS) + MQTT + SNTP poll loop | 1024 | 34 % |
| sensor | 2 | 100 ms `vTaskDelayUntil` | 512 | 48 % |
| ui | 2 | 50 ms (keys, LED, buzzer; LCD every 500 ms) | 640 | 37 % |
| audio_tx | 2 | queue: one 1 s window → 16 MQTT publishes | 384 | 38 % |
| health | 1 | 1 s (watchdog), metrics every 10 s | 512 | 59 % |

**Why these priorities.** The audio path is the only hard deadline: a DMA half-buffer fills in 32 ms, and the
task must copy it before the next one completes. It gets the highest application priority, and the measured
ISR→task latency is at most 22 µs. The RW007 transfer task comes next, because the module's SPI handshake
times out if it is starved. Networking and the event manager (3) must react quickly to commands and acks.
Sensing and UI (2) are periodic and tolerant of a few milliseconds of jitter. Health (1) only observes.

### 6.3 Communication between tasks

| Mechanism | Where |
|---|---|
| Task notification from ISR | audio DMA half/full → AudioTask (bits 1/2); RW007 EXTI → wifi_xfer |
| Queues | `g_app_q` (16 messages: samples, cry/ack commands, keys, loud sound) → EventMgr; AudioTask → AudioTxTask (buffer index, ping-pong of two 1 s windows); MQTT publish pool and queue (6); RW007 TX/RX packet pools |
| Mutexes | shared app state; each soft-I2C bus; RW007 command channel; logger |
| Event group / binary semaphore | RW007 driver state, command responses |
| Software timers | kernel timer service (lwIP timeouts run inside NetTask) |

### 6.4 Reliability features

- **Offline event ring (32 entries):** every event is timestamped when it happens and published with QoS 1
  when the link is up. When full, the oldest entry is overwritten and counted.
- **Reconnect:** Wi-Fi and MQTT reconnect with backoff. The LCD shows the link state, and the LED blinks yellow
  while disconnected. The MQTT last will (`status = offline`, retained) tells the backend at once.
- **Offline loud-sound fallback (ML-9):** without the backend, a window louder than −30 dBFS raises a
  `LOUD_SOUND` warning (at most every 15 s) and "LOUD SOUND (offline)" on the LCD. It is never labelled "cry".
- **Sensor faults:** a sensor read failure leads to a retry, then a re-init, then a fault flag and event. The LCD
  shows `--` with "fault". The board never reports a room as OK when it can't read it.
- **Watchdog:** IWDG of about 8.2 s, refreshed only when all five monitored tasks have checked in on time.
  Verified with a deliberate hang (§9.4).
- **Metrics:** free/minimum heap, per-task stack high-water marks, sensor period and jitter (DWT), worst
  DMA-ISR→task latency, audio counters and worst check-in gaps. They are logged every 10 s and sent in telemetry.

## 7. Audio and machine-learning pipeline

### 7.1 Capture

- **Codec setup:** the ES8388 is an I2S slave with PGA +24 dB. The STM32's I2S3 is the full-duplex master at
  8 kHz, 16-bit, and the microphone is on the left channel (auto-detected at boot).
- **Keeping the clocks running:** the master only keeps clocking while it has data to send, so a circular TX DMA
  feeds it zeros forever. RX DMA uses two halves of 256 frames.
- **Gain:** AudioTask applies +12 dB of saturating digital gain.
- **Windows:** it builds 1 s windows (8000 samples, 16 KB) in a ping-pong pair, so the next window fills while
  the previous one uploads.
- **Why 8 kHz:** the classifier only uses 0–4 kHz (see 7.3), and the lower rate halves RAM and bandwidth.

### 7.2 Energy gate (privacy)

A window is sent only if it is at least 6 dB above the room's noise floor. The floor is the quietest window of
the last 60 s, and the gate is clamped to −50…−30 dBFS. The next two windows are also sent (hold of three), so
a cry's tail is not cut off. Steady noise such as a fan is never sent: in our room 0 of 74 fan-only windows
went out. Anything louder than −30 dBFS always goes through.

### 7.3 Model

- **Features** (`backend/api/app/features.py`, shared by training and serving, so they can't drift): the mean
  and standard deviation of 40 log-mel bands and 13 MFCCs, plus spectral centroid, roll-off, flatness, flux,
  zero-crossing rate and a 250–650 Hz harmonicity ratio. That is 117 values.
  - Audio is band-limited to 4 kHz and peak-normalised. Every dataset therefore shares one bandwidth, and
    loudness is not a feature.
  - Windows below −54 dBFS get p = 0.
- **Classifier:** HistGradientBoosting, chosen by grouped 4-fold cross-validation over logistic regression,
  random forest and gradient boosting.
  - Threshold **0.610**, the maximum-F1 point on out-of-fold validation predictions.
  - **Alert rule:** 2 of the last 3 windows at or above the threshold within 12 s. Then a 60 s cooldown, which
    an acknowledgement clears.
- **Data**, split **by source, recording or speaker** so nothing in the test set was heard in training:
  - ESC-50 (CC BY-NC): cries plus 49 other classes as hard negatives.
  - donateacry: real infant cries.
  - FSDD (CC BY-SA): adult speech.
  - Synthetic room tone.
  - In-room recordings made through the board of training-split clips and fan noise (v3).
  - 300 synthetic melodies (v4).
  - The **test set** adds 31 excerpts of 11 openly licensed real music recordings, never trained on.
  - Details and licences: `docs/results/ml_eval.md` §2 and `ml_eval_music.md`.

### 7.4 Why inference runs on the backend (measured)

| Constraint | Measurement |
|---|---|
| SRAM left on the board | 105.7 KB of 128 KB SRAM already used: two 16 KB audio windows, lwIP 33 KB, RW007 buffers 17 KB, event ring 8 KB |
| Model size | 764 KB serialised (gradient-boosted trees + feature pipeline with FFT, mel filterbank, DCT) |
| Backend cost | feature extraction + inference **6.5 ms mean, 7.7 ms p95** per 1 s window (`bench_latency.py`) |
| Transfer cost | 16 KB per window, 20–30 ms upload over RW007 (measured per window) |
| Iteration speed | the model was retrained four times today (v1→v4), and each version is deployed by restarting one container |

Running the trees on the MCU would be possible in flash, but the 16 KB feature front end plus a second audio
buffer don't fit in the remaining SRAM next to lwIP. The cost is privacy: audio leaves the board. We limit
it with the adaptive gate, 1 s windows, no audio storage anywhere (the backend deletes each window right after
inference; Mosquitto never queues QoS 0 audio) and a per-device ACL.

### 7.5 Results

| Evaluation | Cries detected | False alarms | Source |
|---|---:|---:|---|
| Offline held-out test, v4 (section 4 + 5c of `ml_eval.md`) | **98/107** | 8/193 non-music, 8/31 music | `ml_eval.md`, `ml_eval_music.md` |
| Fresh negatives (294 ESC-50 clips no decision used) | – | 8/294 | `ml_eval.md` |
| Board recordings of held-out clips (offline replay) | 9/10 | 0/10 | `ml_eval.md` §5b |
| **Over the air, v4, through the board mic (20 + 20)** | **20/20** | 6/20 (3 of 6 music) | `m8_live_audio.md` |

Iteration history (each step changed only the training data; the test sets stayed fixed):

| Version | Change | Effect |
|---|---|---|
| v1 | first model | animal sounds caused false alarms; collapsed under noise |
| v2 | more negatives, noise augmentation | episode F1 0.91; but only 5/10 live cries detected through the board mic |
| v3 | in-room calibration recordings made through the board | live 10/10 cries, 3/10 false alarms (cat, cough, rooster) |
| v4 | synthetic music negatives | real-music false alarms 14/31 → 8/31; other negatives 11 → 8/193; offline recall 100 → 98/107 |

## 8. Backend and app

### 8.1 Backend (`backend/`, `docker compose up -d`)

- **Mosquitto 2:** no anonymous access, password file, per-user ACL. The device may only publish under
  `babymon/spark01/#` and read its own `cmd` topic. Persistence is on.
- **FastAPI service:** MQTT ingest, chunk reassembly, inference, AlertEngine, SQLite (`readings`, `events`,
  `inferences`, `device_status`), REST plus WebSocket with a Bearer token.

| Topic | Direction | QoS | Payload |
|---|---|---:|---|
| `babymon/spark01/telemetry` | device → backend | 0 | every 5 s: `ts, t_c, rh, lux, prox, ax/ay/az, tilt_deg, moved, rssi, heap_free/min, uptime_s, jit_us, ev_pending/dropped, snd_dbfs, aud_sent/drop, aud_lat_us, ...` |
| `babymon/spark01/event` | device → backend | 1 | `{ts, up_ms, seq, type, severity, detail}`; types `temp_high/low, rh_high/low, device_tilted, obstructed, fault_*, LOUD_SOUND, ack, mute, self_test, boot` |
| `babymon/spark01/audio` | device → backend | 0 | binary `BMA1` header (win_id, chunk idx/n, sample rate, capture ts) + 500 PCM16 samples; 16 chunks per 1 s window |
| `babymon/spark01/heartbeat` | device → backend | 0 | uptime, heap, RSSI, SPI transfer/error counters, reconnects |
| `babymon/spark01/status` | device → backend | 1, retained | `online` / last will `offline` |
| `babymon/spark01/cmd` | backend → device | 1 | `{"type":"cry","state":1,"prob":..,"event_id":..}`, `{"type":"ack","event_id":..}`, `{"type":"wd_test"}` (test hook) |

REST: `GET /api/health, /api/latest, /api/readings, /api/events?type&q&since_ms, /api/inferences, /api/settings`,
`POST /api/events/{id}/ack, /api/events/{id}/delivered`. `WS /ws?token=` pushes readings, inferences, events
and acks. The backend raises `DEVICE_OFFLINE` after 30 s without data and `DEVICE_ONLINE` when data returns.
16 pytest tests cover alert rules, debounce, chunk reassembly and API auth.

### 8.2 Android app (`android/`)

Kotlin + Jetpack Compose. It is a standard Gradle project (AGP 8.7.3, SDK 35, min SDK 26), built with the
Gradle wrapper from the command line; it opens unchanged in Android Studio.

- **Dashboard:** temperature, humidity, light, tilt, proximity, cry state and probability, online/offline,
  RSSI, "Last update hh:mm:ss" and a **STALE** badge after 30 s.
- **Foreground service:** keeps a WebSocket open (backoff from 1 to 30 s, 15 s polling fallback) and posts
  notifications on a high-priority **Cry alert** channel and a separate Environment/Device channel. Each
  notification has an **Acknowledge** action.
- **History:** events and readings, category filter, text search; event detail with Acknowledge.
- **Settings:** server URL, token, read-only alert thresholds, connection test. An error banner distinguishes
  "can't reach server" from "token wrong". All network calls run off the main thread.
- **About:** carries the disclaimer.
- The app reports when it received each alert (`/delivered`), corrected by the phone-to-server clock offset.
  That is how the phone latency in §9.3 is measured.

## 9. Test results

| Area (brief) | Evidence | Result |
|---|---|---|
| Audio classification | `ml_eval.md`, `ml_eval_music.md`, `m8_live_audio.md` | §7.5, §9.2 |
| End-to-end notification | `e2e_latency.csv`, `e2e_latency.md` | 20/20 cry alerts delivered; sound → phone median 2.75 s, max 7.74 s |
| Onboard sensing | `m8_sensing.md`, `m8/sensing_readings.csv` | breath +1.7 °C / +23 % RH, flashlight 9 → 968 lx, cover → 0 lx, tilt 36° → alarm + clear with hysteresis |
| Real-time firmware | `rtos_metrics.md` | soak: 0 overruns, 0 failed publishes, ISR→task ≤ 22 µs, stack margin ≥ 41 %, heap flat |
| Connectivity / resilience | `rtos_metrics.md` §3, `m7/broker_outage_serial.txt` | 60 s broker outage: offline alert on the phone in < 1 s, loud sound queued on the board, delivered with its original time after reconnect, 0 events lost |
| Watchdog | `m7/watchdog_test_log.txt` | deliberate task hang → reset in 2.7 s + 8 s → boot event "reset cause: watchdog" |
| UI and controls | §9.7 photos and screenshots (`docs/media/`), demo video | ack from phone ↔ board, mute, self-test, stale, normal/alert/offline screens |
| Unit tests | `m4/unity_native_tests.txt`, `m8/pytest_output.txt` | 14 Unity tests (event logic), 16 pytest tests: all pass |
| Static analysis | `m8/pio_check.txt` | own code: 0 high/medium, 7 low style notes (1 real issue fixed) |

### 9.1 Bugs the tests found (and fixes)

| Test | Bug | Fix |
|---|---|---|
| Live audio run 1 | cries from the speaker stayed below the send gate | +12 dB digital gain, speaker 10–15 cm |
| Live run 2 | room fan scored up to 0.9; cries through the speaker scored low | v3 in-room calibration data |
| Watchdog test | a warm MCU reset left the ES8388 in a noisy state (−8 dBFS, false cry alerts) | codec soft reset at init |
| Broker outage | device flushed its queue before the backend re-subscribed; 4 events lost | persistent MQTT session for the backend |
| Soak | fixed gate streamed every second of fan noise (privacy) | adaptive noise-floor gate |
| Music test set | 14/31 music clips raised a cry alert | v4 synthetic-music negatives |
| Retraining twice | 6 room windows switched between train and test (set iteration order) | deterministic session assignment |

### 9.2 Over-the-air classification (20 + 20 held-out clips, board microphone)

The clips came from the laptop speaker at 10–15 cm, with firmware 0.6.0 (adaptive gate; 1.0.0 only adds a static-analysis fix) and model v4 (`m8_live_audio.md`).

| | predicted non-cry | predicted cry |
|---|---:|---:|
| **actual non-cry (20)** | 14 | 6 |
| **actual cry (20)** | 0 | **20** |

- **Overall:** recall 1.00, precision 0.77, F1 0.87.
- **False alarms:** 3 of the 6 music excerpts (two chorales, ragtime piano), sneezing, footsteps and a dog.
  None came from speech, laughing, coughing, cat, rooster, crow, vacuum cleaner, rain, door knock, keyboard
  or clapping.
- **Room noise:** 30 s of room noise on its own sent 4 windows and raised no alert.
- **Music matches the offline result:** the same 3 music clips alert in the offline evaluation and the same 3
  don't, so the room and the microphone didn't change the model's music decisions.
- **Uncertainty:** with 20 + 20 clips the 95 % intervals are wide (recall 83–100 %).

### 9.3 End-to-end latency to the phone

20 trials (the 20 cry clips of §9.2), with timestamps from three clocks (`e2e_latency.csv`):

- **sound start:** laptop clock, play log + 0.6 s player start-up;
- **backend alert:** server clock;
- **phone receive:** the app converts it to server time using the clock offset it measures on every API call.

| Hop | Median | Min | Max |
|---|---:|---:|---:|
| Sound start → backend CRY alert | 2.74 s | 0.77 s | 7.69 s |
| Backend alert → phone notification (WebSocket) | 0.02 s | −0.03 s | 0.15 s |
| **Sound start → phone notification** | **2.75 s** | 0.78 s | 7.74 s |

All 20 alerts reached the phone (target: median ≤ 5 s, worst ≤ 10 s). Almost all the time is the confirmation
rule by design: two 1 s cry windows must be heard. The slowest trials are clips that start quietly or with a
pause, so the second positive window comes later. The −0.03 s minimum is the residual error of the phone-clock
correction.

### 9.4 Watchdog and recovery

See `rtos_metrics.md` §2–3.

### 9.5 Onboard sensing under controlled changes

Details in `m8_sensing.md`. Every sensor followed the stimulus within one 5 s telemetry period and recovered
afterwards:

| Stimulus | Change |
|---|---|
| Breath and warm hands | 31.99 → 33.66 °C, 74.6 → 97.5 % RH |
| Paper/hand over the board | 8.8 → 0 lx |
| Phone flashlight | 1.8 → 968 lx |
| Tilt | 3° → 36°: `DEVICE_TILTED` at 32.6°, cleared at 21.3° (5° hysteresis) |

Finding: the obstruction alarm (proximity ≥ 800 counts for 10 s) does not trigger for a hand at 1 cm (46–104
counts). It needs something touching the sensor, such as a blanket. There was no reference thermometer, so
absolute accuracy relies on the AHT21 datasheet (±0.3 °C, ±2 % RH).

### 9.6 Static analysis

`pio check -e rt_spark` runs cppcheck with warning, style, performance and portability checks (FreeRTOS kernel
excluded), output in `m8/pio_check.txt`.

- **Our code:** 0 high, 0 medium, 7 low findings.
  - We fixed one real issue: `event_task.c` read a string before checking the index bound (`arrayIndexThenCheck`).
  - The rest are style suggestions ("could be const", "scope could be reduced"), plus one false positive:
    `lcd_st7789.c:98` "redundant initialisation" is a sequence of volatile reads that clock dummy bytes out of
    the LCD controller.
- **Vendored lwIP 2.1.2:** 1 high and 1 medium finding (uninitialised `new_addr` in `netif.c`, redundant null
  check in `etharp.c`), both known cppcheck false positives on lwIP macros. Third-party code was not modified.

### 9.7 Photos and screenshots (`docs/media/`)

| Normal | Cry alarm | Server offline |
|---|---|---|
| ![LCD normal](media/board_lcd_normal.jpg) | ![LCD crying](media/board_lcd_cry_alarm.jpg) | ![LCD offline](media/board_lcd_offline.jpg) |
| ![App dashboard](media/app_dashboard.png) | ![App cry alert](media/app_cry_alert.png) | ![App offline and stale](media/app_offline_stale.png) |

- **Normal:** LCD with readings, "WiFi+MQTT OK", last sync 2 s ago. The app dashboard is ONLINE/LIVE with the
  thresholds and an open tilt alert.
- **Cry alarm:** LCD shows "CRYING! p=0.96" with the buzzer on. The app shows "Possible cry (confirming)" and the
  open "Possible baby crying" alert with an Ack button.
- **Server offline (broker stopped):** LCD shows "Net: MQTT", last sync 53 s ago. The app shows **MONITOR
  OFFLINE** and **STALE**, "Last update 58 s ago", and a "Monitor offline" alert.
- **More screenshots:** `app_history.png`, `app_settings.png` (thresholds and model `cry-hist_gboost-v4`, token
  masked) and `app_about.png` (disclaimer).

## 10. Safety, privacy and security

- **Not a medical device** (disclaimer in the README, the app's About screen and this report).
  It doesn't detect breathing or the baby's movement; tilt and motion refer to the **device**.
- **No continuous audio.** Only windows above the adaptive gate are sent, and each is processed in memory and
  deleted after inference. Only the probability is stored. Mosquitto does not queue QoS 0 audio. The board
  stores no audio. Calibration recordings were made on purpose with `ml/record_device.py` and stay in the
  git-ignored `ml/data/`.
- **Authentication everywhere:** MQTT username/password with a per-user ACL (the device can't read other topics
  or publish outside its prefix) and an API Bearer token. Secrets live in `secrets.h` and `.env`, which are
  gitignored; `*.example` templates are committed.
- **Transport encryption is not used.** The board has no TLS (mbedTLS would need about 40 KB more SRAM, which
  isn't available). This is acceptable on an isolated home LAN for a prototype, not for a product.
- **Alarm fatigue:** the 2-of-3 rule, a 60 s cooldown, ACK/MUTE keys, buzzer auto-silence and one notification
  per event limit repeated alerts.

## 11. Limitations and future work

- The classifier's false alarms on music with sustained melodies (8/31) and on cry look-alikes (cat, cough)
  remain. More real music and household recordings, or a pretrained audio embedding, would help.
- The calibration data come from one room, one board and one speaker. Playback through a laptop speaker is
  not a real baby; real cries are louder and closer to the mic's dynamic range limit.
- No TLS on the board, no persistent event log (RAM ring of 32 only), single device id.
- The sensor jitter (13 ms worst case at 100 ms) comes from network bursts at higher priority. This is fine for
  room sensing but would need a separate timer-driven sampler for tighter timing.

## 12. Team and subsystem ownership

All development ran on one laptop; each member presents one subsystem and its interfaces.

| Member | Subsystem to explain | Key points |
|---|---|---|
| Renato G. Beroy | Firmware and hardware | FreeRTOS integration (TIM6 timebase, IRQ priorities, CCM heap), task table and priorities, I2S full-duplex DMA trick, RW007 + lwIP + MQTT, offline ring, watchdog check-ins, adaptive gate |
| Sherie Grace L. Lupoz | Backend and ML | MQTT topics + ACL, chunk reassembly, features + model, source-disjoint split, threshold choice, 2-of-3 rule, v1→v4 iteration, why inference is on the backend, privacy |
| Mary Grace V. Soronio | Android app and testing | foreground WebSocket service, notification channels + acknowledge, stale/error handling, latency measurement, test campaign and results |

## 13. Attribution

- **FreeRTOS Kernel V10.3.1:** © Amazon.com, Inc., MIT License, via STM32CubeF4.
- **STM32CubeF4 HAL/CMSIS and lwIP 2.1.2:** STMicroelectronics (BSD-3-Clause) and the lwIP authors (BSD).
- **RW007 SPI host protocol:** ported from RT-Thread's `rw007` package (Apache-2.0). Board pin facts are from
  the RT-Thread `stm32f407-rt-spark` BSP (Apache-2.0). No RT-Thread OS or driver code runs on the board.
- **Datasets:**
  - ESC-50 (K. Piczak, CC BY-NC 3.0).
  - donateacry corpus.
  - Free Spoken Digit Dataset (CC BY-SA 4.0).
  - librosa example recordings (per-file CC BY / CC BY-NC / public domain, listed in `ml_eval_music.md`).
- **Libraries:** scikit-learn, NumPy, SciPy, FastAPI, paho-mqtt, Eclipse Mosquitto, OkHttp, Jetpack Compose.
- **AI assistance:** code and documents were developed with Claude (Anthropic) as a coding assistant, under the
  team's direction and review. Commits carry a `Co-Authored-By` trailer.
