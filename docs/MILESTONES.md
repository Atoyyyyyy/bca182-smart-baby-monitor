# Milestones and Progress Tracker — Smart Baby Monitor

Requirements: [`PRD.md`](PRD.md). **Deadline: tonight, 2026-12-15 (~23:30).** Every task runs on Renato's laptop.
Tick boxes as we go. Every milestone ends with a **git commit** and saved **evidence** (logs/screenshots in `docs/results/`).

Status key: `TODO` · `DOING` · `DONE` · `CUT` · `BLOCKED`

## Overview (clock times, 2026-12-15)

| # | Milestone | Track | Timebox | Status | Done when |
|---|---|---|---|---|---|
| M0 | Bring-up gate | Firmware | 13:50 – 14:30 | **DONE** 14:25 | Build + flash + COM3 log + LED blink from a FreeRTOS task |
| M1 | Wi-Fi spike (RW007 + lwIP + MQTT) | Firmware | 14:30 – **17:00 hard stop** | **DONE** 14:47 | Board gets DHCP on "Raemon!" and publishes to Mosquitto, **or** Plan B chosen |
| M2 | Backend skeleton + simulator | Server | 14:30 – 16:30 (interleaved) | **DONE** 14:50 | Simulator → MQTT → DB → REST/WS works with auth |
| M3 | Cry classifier + evaluation | ML | 15:30 – 18:00 (training in background) | **DONE** 15:10 | Model trained; 20+20 unseen test report generated |
| M4 | Sensors + local UI + event logic | Firmware | 17:00 – 18:30 | **DONE** 15:23 | Live T/RH/lux/prox/tilt on LCD + alarms + buttons + unit tests |
| M5 | Audio: ES8388 probe → cry loop | Firmware + Server | 18:30 – 19:30 | **DONE** 16:25 | Cry clip → backend CRY event → device local alarm (board mic **or** laptop-mic node) |
| M6 | Android app | App | 17:30 – 20:30 (interleaved) | **DONE** 16:25 | Dashboard, notification, history, ack, stale, errors on a real phone |
| M7 | Integration, resilience, metrics | All | 20:00 – 21:30 | **DONE** 18:43 | All tasks running together; Wi-Fi drop/recover works; metrics logged |
| M8 | Test campaign + evidence | All | 21:30 – 22:30 | **DONE** 19:32 | Every row of PRD §5.6 has saved evidence |
| M9 | Docs, demo video, tag, submit | Docs | 22:30 – 23:30 | **DONE** 19:36 (video: team) | README/report/ML doc/results pushed; `v1.0-submission` tagged; release with APK; demo video still to be recorded by the team |

---

## Pre-flight (status)

- [x] Network: board, laptop and phone all use the home Wi-Fi **"Raemon!"** (2.4 GHz ch 1, WPA2). Mobile load isn't needed. Backend at `192.168.1.6`
- [ ] **Renato:** type the Wi-Fi password into `firmware/include/secrets.h` (gitignored)
- [ ] Windows marks "Raemon!" as a **Public** network, which blocks inbound connections to MQTT 1883 and the API 8000. Switch it to **Private** (Settings → Network → Wi-Fi → Raemon! → Private), or allow those ports (needs admin once)
- [x] Docker running · `gh` logged in (account `Atoyyyyyy`)
- [x] Android toolchain without Android Studio: JDK 17, SDK platform 35, build-tools 35.0.0, platform-tools, Gradle 8.10.2 installed
- [x] Team: all work on this laptop. Each member still needs to explain one subsystem at the defense (see the M9 explainer list)
- [ ] Microphone: none on hand, and none will be bought. **Plan:** probe the onboard ES8388 for a mic signal in M5. If there's no signal, a **laptop-mic audio node** sends 1 s windows to the backend, documented as a limitation
- [ ] Read off the board: **buzzer** location/pin label, AHT10 vs **AHT21** marking, W25Q64 vs W25Q128, any "MIC" marking

---

## M0 — Bring-up gate (H0 – H1.5) · Firmware

The brief requires this before anything else.

- [x] `git init`, repo layout (`firmware/ backend/ ml/ app/ docs/`), `.gitignore` (`.pio/`, `secrets.h`, `.env`, datasets, course PDF), private GitHub remote, `dev` branch
- [x] Custom board manifest `firmware/boards/rt_spark_f407zg.json` (STM32F407ZGT6, 168 MHz, 1 MB / 128 KB + 64 KB CCM, upload `stlink`, OpenOCD `stm32f4x`)
- [x] `platformio.ini`: `platform = ststm32@20.0.0`, `framework = stm32cube`, custom `stm32f4xx_hal_conf.h`, `lib_archive = no`, FPU pre-script, `monitor_port = COM3`
- [x] FreeRTOS V10.3.1 vendored in `firmware/lib/FreeRTOS` (ARM_CM4F + heap_4, 56 KB heap in **CCM**), `configASSERT`, stack-overflow + malloc-failed hooks
- [x] Clock 168 MHz from HSE 8 MHz (**verified**: HSE started). HAL timebase on **TIM6**. NVIC group 4, max-syscall priority 5
- [x] USART1 logger (PA9/PA10) with a mutex-protected `log_printf`. **Verified:** USART1 = ST-LINK VCP on COM3
- [x] `BlinkTask` (500 ms, `vTaskDelayUntil`) + `HealthTask` (2 s: heap, min-heap, stack HWM). Measured period = 2000 ms
- [x] Status LED verified: PF12 red + PF11 green are one **bi-colour LED, active-low** (red+green = yellow)
- [x] README "Build environment" section: exact versions, steps to build/flash/monitor, FreeRTOS integration notes

**Evidence:** `docs/results/m0/serial_boot_log.txt` (boot banner: SYSCLK 168 MHz from HSE, scheduler start, 2 s health ticks). Still to do: a short phone video of the blinking LED for the demo.
**Commit:** `feat(fw): bring-up gate — FreeRTOS blink + UART log`

---

## M1 — Wi-Fi spike (H1.5 – H4.5, hard stop) · Firmware · **critical path**

- [x] SPI2 (PB13/PC2/PC3, mode 0, 10.5 MHz) + RW007 control pins (CS PF10, INT/BUSY PG11 on EXTI15_10 prio 6, RST PG15) + boot-strap/reset sequence
- [x] RW007 SPI host protocol ported (Apache-2.0 RT-Thread `rw007`, attributed) to HAL + FreeRTOS: event group, queues, mutex; `wifi_xfer` task prio 4
- [x] lwIP 2.1.2 (NO_SYS=1, owned by `net` task prio 3) + netif on RW007 Ethernet frames + DHCP + SNTP
- [x] Joined "Raemon!" (scan -> JOIN -> CONNECT event in ~2.3 s), DHCP 192.168.1.14, SNTP synced
- [x] lwIP MQTT client: user/pass auth, LWT `offline` (retained), `status=online`, heartbeat every 5 s, subscribes `cmd`
- [x] Go/no-go: **GO**. Plan A works, so Plan B isn't needed

**Evidence:** `docs/results/m1/serial_wifi_mqtt_log.txt`, `docs/results/m1/broker_side_mosquitto_sub.txt` (status online + heartbeats with `spi_err: 0`).
**Commit:** `feat(fw): RW007 SPI wifi + lwIP + MQTT connect`

---

## M2 — Backend skeleton + simulator (H1.5 – H4, parallel) · Server

- [x] `backend/docker-compose.yml`: Mosquitto (no anonymous access, password file, ACL) + FastAPI app. `.env.example`
- [x] SQLite schema: `readings`, `events`, `device_status`, `acks`
- [x] MQTT ingest worker (telemetry, events, status/LWT)
- [x] REST with Bearer token: `/api/latest`, `/api/readings`, `/api/events` (filter + search), `POST /api/events/{id}/ack`, `/api/settings`, `/api/health`. `WS /ws` live push
- [x] Alert engine: hysteresis, debounce, cooldown, device-offline detection (LWT + 30 s silence)
- [x] `backend/tools/simulate_device.py`: fake telemetry + cry/env/fault events
- [x] pytest for alert rules + API auth (15 tests). Found and fixed a bug: pre-ack windows were confirming a new cry episode

**Evidence:** pytest output; `curl` of the endpoints; DB rows from the simulator.
**Commit:** `feat(backend): mqtt ingest, sqlite, REST/WS API, alert engine, simulator`

---

## M3 — Cry classifier + evaluation (H2 – H6, parallel) · ML

- [x] Test set fixed first and source-disjoint: ESC-50 fold 5, donateacry uploaders by hash, FSDD speaker `theo`, synthetic room tone. **107 cry + 193 non-cry clips**, plus 294 "fresh" negatives (`docs/results/ml_dataset_split.csv`)
- [x] Train: ESC-50 (all 2000 clips) + donateacry (457 cries) + FSDD speech + synthetic noise; class-balanced weights; noise augmentation at 0-20 dB SNR
- [x] Features: 117 log-mel/MFCC/spectral statistics, band-limited to 0-4 kHz so every source has the same bandwidth (`backend/api/app/features.py`, shared by train and serve). *Decision: YAMNet dropped. No TF dependency in a slim image; NumPy features are reproducible*
- [x] Model selected by grouped 4-fold CV (logreg / RF / **HistGradientBoosting**). Threshold 0.567 = max F1 on out-of-fold validation. 2-of-3 confirmation through the production `AlertEngine`
- [x] `ml/train.py` → `docs/results/ml_eval.md` (+ v1 baseline and iteration history), `ml_metrics.json`
- [x] Model `ml/models/cry_model.joblib` (659 KB) loaded by the backend; audio reassembly → inference → audio deleted (never stored)

**Results (v2, held-out):** episode P/R/F1 **0.907/0.907/0.907**, window ROC-AUC 0.975, false alarms 10/193 test and 15/294 fresh negatives, recall 0.87 at 10 dB SNR pink noise, 0.82 at 10 dB with unseen real ambient sound, 5.8 ms per window.
**Evidence:** `docs/results/ml_eval.md` (confusion matrices as tables), `ml_eval_v1_baseline.md`, `ml_metrics.json`.
**Commit:** `feat(ml): YAMNet-embedding cry classifier + evaluation report`

---

## M4 — Sensors + local UI + event logic (H4.5 – H7) · Firmware

- [x] Soft-I²C (own driver, DWT-timed, mutex per bus) on PF0/PF1 + PE0/PE1. Probe: AHT 0x38 ✓, AP3216C 0x1E ✓, ICM 0x68 ✓ (WHO_AM_I 0xAF = ICM-20608-G), **ES8388 0x10 ✓**
- [x] AHT21 confirmed (status 0x18, CRC byte present), trigger/fetch split so the 80 ms conversion never blocks
- [x] AP3216C lux + proximity; ICM20608 tilt (vs boot reference, re-zeroed by ACK) + motion flag
- [x] `SensorTask` 100 ms `vTaskDelayUntil` (period 100000 µs, jitter_max 16 µs measured with DWT), retry → re-init → fault flag
- [x] LCD ST7789V3 (ID 0x81b3) over FSMC: status screen 2 Hz, line-cached redraw. **Verified readable by Renato**
- [x] LED + buzzer (**PB0 TIM3_CH3, confirmed audible**) patterns; keys LEFT=ACK, RIGHT=MUTE 5 min, DOWN=TEST (verified on board). *Polling at 50 ms with debounce instead of EXTI, which is simpler and deterministic*
- [x] `lib/event_logic` (hysteresis, persistence, faults, ACK/MUTE/cooldown/auto-silence alarm FSM) + **14 Unity tests pass** (`pio test -e native` in Docker gcc)
- [x] Telemetry JSON every 5 s (PRD field names) + events through a 32-entry offline ring buffer (boot events queued before Wi-Fi were delivered after connect)

**Evidence:** `docs/results/m4/serial_sensors_events_log.txt`, `docs/results/m4/unity_native_tests.txt`. Still to capture: LCD photo and controlled-change demo for M8.
**Commit:** `feat(fw): onboard sensors, LCD status UI, alarms, buttons, event logic + tests`

---

## M5 — Audio capture → cry loop (H7 – H9.5) · Firmware + Server

- [x] Mic driver: **onboard ES8388** (no external mic needed). I2S3 full-duplex (master TX feeds the clocks via circular TX DMA, I2S3ext RX DMA1_Stream2), **8 kHz** mono 16-bit (= the model's 0–4 kHz band), PGA +24 dB plus +12 dB digital gain. DMA half/full ISR (prio 6) → task notification. Measured ISR→task latency **max 431 µs**, 0 overruns
- [x] Two 1 s window buffers (ping-pong with AudioTxTask). Fixed energy gate (−50 dBFS) + 3-window hold. Overrun/drop counters in telemetry + health log. (Adaptive noise floor not done: with the room fan the floor is always above the gate. Decision log.)
- [x] 1 s window → 16 × 1 KB `BMA1` chunks on `babymon/spark01/audio` (QoS0, ~25 ms per window). Backend reassembles, infers, deletes the audio
- [x] Backend 2-of-3 confirmation → `CRY` event → DB + WS push + cmd to the device
- [x] Device local cry alarm (LCD/LED/buzzer), cleared by ACK from the board or the app
- [ ] Offline fallback "loud sound (unclassified)" → moved to M7
- [x] Measured: capture 1 s, upload ~25 ms, inference ~6 ms, sound onset → alert median ~3 s (2-of-3 needs 2 s of audio). Three live runs + v3 in-room calibration: `docs/results/m5_live_audio.md`

**Evidence:** log of one complete trial with timestamps at each hop.
**Commit:** `feat: audio acquisition, energy gate, backend cry inference loop`

---

## M6 — Android app (H5 – H10, parallel) · App

- [x] Project: Kotlin + Jetpack Compose, OkHttp, StateFlow (`android/`, Gradle 8.10.2 CLI + wrapper, no Android Studio)
- [x] Dashboard: T/RH/lux/tilt/prox, cry state + probability, online/offline, RSSI, "Last update", **STALE** badge (>30 s)
- [x] Foreground service holding the WebSocket (backoff 1→30 s, 15 s poll fallback) → channels **Cry alert** (high), Environment/Device
- [x] History: events + readings, category filter, server-side search
- [x] Event detail + **Acknowledge** (dialog, dashboard, and notification action)
- [x] Settings: server URL, token, thresholds (read-only), connection test
- [x] Error banner ("Can't reach server — showing data from hh:mm" / token wrong) + backoff. Network off the main thread. About + disclaimer
- [x] APK built and installed on the phone (Android 10, sideloaded over the LAN since there is no data cable); verified live with the real device

**Evidence:** screenshots of each screen + notification; APK in the release.
**Commit:** `feat(app): dashboard, alerts, history, ack, settings, stale/error states`

---

## M7 — Integration, resilience, metrics (H9.5 – H12) · All

- [x] Final task set running together, priorities/periods/stacks documented (`docs/results/rtos_metrics.md` §1)
- [x] Offline RAM queue (32 events) + reconnect with backoff + fault state on LCD/LED/status topic. Broker-outage test: queued LOUD_SOUND delivered with its original timestamp
- [x] SNTP time on every message (epoch ms); events queued offline keep their capture time
- [x] `HealthTask`: heap free/min-ever, stack HWM per task, sensor period/jitter (DWT), worst ISR→task latency. **IWDG with per-task check-ins**, proven with a `wd_test` command
- [x] Sensor fault handling (retry → re-init → fault flag, LCD shows `--` + fault, never "OK") (M4)
- [x] Backend device-offline alert → app notification (delivered in < 1 s)
- [x] 10-minute soak: 0 audio overruns, 0 faults/resets, 0 failed publishes, worst stack use 59 % (margin ≥ 41 %)
- [x] Offline "loud sound (unclassified)" fallback (ML-9): LCD + LOUD_SOUND event, never "cry"
- [x] Bugs found and fixed: codec not reset by a warm MCU reset; events lost when the device reconnected before the backend; fixed gate streamed all room audio (adaptive gate added)

**Evidence:** `docs/results/rtos_metrics.md`, `docs/results/m7/` (soak, watchdog, outage logs).
**Commit:** `feat: integration, offline queue, reconnect, health metrics, watchdog`

---

## M8 — Test campaign + evidence (H12 – H14) · All

- [x] **ML:** offline held-out test (98/107 cries, 8/193 + 8/31 music false alarms) and **20 + 20 over the air: 20/20 cries, 6/20 false alarms** (`m8_live_audio.md`)
- [x] **E2E:** 20 trials → `e2e_latency.csv`: 20/20 delivered, sound → phone median 2.75 s, max 7.74 s
- [x] **Sensing:** controlled changes (breath, cover, flashlight, tilt) → `m8_sensing.md`. No reference thermometer available (stated)
- [x] **RTOS:** `rtos_metrics.md` (soak, task table, memory map)
- [x] **Resilience:** broker off 60 s → offline alert on phone, LOUD_SOUND queued on the board, delivered after reconnect (`rtos_metrics.md` §3). Watchdog reset test
- [x] **UI/controls:** photos/screenshots of normal, cry alarm, offline/stale (`docs/media/`, report §9.7); ack app ↔ board verified
- [x] **Unit tests:** 14/14 Unity (`m8/unity_native_tests.txt`), 16/16 pytest (`m8/pytest_output.txt`)
- [x] **Static analysis:** `m8/pio_check.txt`: own code 0 high/medium; 1 real finding fixed (fw 1.0.0)

**Commit:** `test: evidence for ML, e2e latency, resilience, RTOS metrics`

---

## M9 — Docs, demo video, tag, submit (H14 – H16) · Docs

- [x] README: overview, results at a glance, exact toolchain versions, build/flash/monitor, backend/ML/app run steps, secrets setup, repo layout, git workflow, attribution
- [x] Report `docs/report.md`: objective, architecture, **component inventory** (used / not used + why), **BOM (no external modules) + justification**, pin map, task/communication design, data flow, ML, results, limitations, safety/privacy/security, team ownership, attribution
- [x] ML documentation: `ml_eval.md` (provenance + licences, split, CV, threshold, confusion matrices, failures, v1→v4), `ml_eval_music.md`, `m8_live_audio.md`, inference-location rationale with measured RAM/timing (report §7.4)
- [x] Git: branches/commits explained in the README, `dev` merged into `main`, tag **`v1.0-submission`**, GitHub release with the APK
- [ ] **Demo video** (≤ 5 min): recorded by the team (optional spoken script: `backend/tools/demo_run.sh`)
- [ ] Each team member rehearses their subsystem: talking points in report §12

---

## Cut list (drop in this order if behind schedule)

1. Device-side TLS (document the measured RAM rationale instead)
2. RGB LED matrix (LEDs + buzzer are enough)
3. Persistent flash/TF event log (the RAM queue satisfies "where practical")
4. On-device feature extraction (send bounded PCM windows instead)
5. FCM push (the foreground-service WebSocket is enough)
6. Runtime threshold updates over `cmd` (compile-time config, view-only in the app)
7. IWDG (keep the health metrics)

**Never cut:** M0 gate · onboard sensors · cry pipeline with the 20+20 unseen evaluation · E2E notification trials · Wi-Fi failure/recovery test · README + report · demo video.

---

## Decision log

| When | Decision | Why |
|---|---|---|
| 18:40 | Adaptive audio gate: room floor (quietest window of the last 60 s) + 6 dB, clamped to −50…−30 dBFS (fw 0.6.0) | The soak showed the fixed gate streamed every second with the fan on (privacy, C8) and fan-only windows caused false alerts. Now 0/74 fan windows are sent |
| 18:38 | Ship **v4** (synthetic-music negatives, threshold 0.610) | Real music false alarms 14/31 → 8/31, other negatives 11 → 8/193, fresh 11 → 8/294; cry recall 100 → 98/107; identical on the board recordings (9/10, 0/10) |
| 18:20 | Music test set from librosa's example recordings (11 tracks, CC BY / CC BY-NC / PD), test-only | Brief C9 names music; none of our datasets had any. Wikimedia API rate-limited us |
| 18:15 | Backend MQTT persistent session (`clean_session=False`), reconnect ≤ 4 s | Outage test lost 4 queued events: the device reconnected before the backend |
| 18:11 | ES8388 soft reset at init | IWDG reset left the codec at −8 dBFS noise → false cry alerts |
| 16:20 | Ship the v3 cry model (in-room calibration) at threshold 0.539: live recall 10/10, 3/10 false alarms on hard look-alikes | A missed cry costs more than a dismissable false alarm. v2 missed 5/10 live cries |
| 16:05 | Android app sideloaded over the LAN (no data cable, Android 10 has no wireless adb). Token typed by the user, never served over HTTP | Keeps the API token off unauthenticated pages |
| 15:55 | Audio at 8 kHz, fixed −50 dBFS gate + 3-window hold, +12 dB digital gain; no adaptive noise floor | 8 kHz = the model's band. The room fan keeps any adaptive floor above the gate anyway |
| 15:35 | Onboard ES8388 mic used; laptop-mic fallback not needed | I2S3 capture works (left channel), so no extra hardware is needed |
| H0 | Inference on the backend (bounded 1 s windows, energy-gated, deleted after inference) | 128 KB DMA SRAM shared with lwIP/LCD/audio. Faster, reproducible training/serving |
| H0 | Custom board manifest instead of `black_f407zg` | The brief forbids assuming an unrelated board profile |
| H0 | Mosquitto + FastAPI + SQLite in Docker Compose | Docker already installed. One command to reproduce |
| 13:55 | Network: the board joins the laptop's home Wi-Fi "Raemon!" (2.4 GHz WPA2) | No mobile load. The device only needs LAN access to the laptop backend. Fallback: Windows Mobile Hotspot (Wi-Fi Direct is supported) |
| 13:55 | Mic: no module, none to buy. Probe the onboard ES8388 first; fallback is a laptop-mic audio node | ML is evaluated on files regardless. Live capture is a documented limitation if the board has no mic |
| 13:55 | Mobile: Android SDK command-line tools + Gradle (no Android Studio IDE) | Saves ~1 GB of downloads. Still a standard Gradle project that opens in Android Studio |
| 13:55 | All work on one laptop, with Claude coding and Renato operating the hardware | Team decision |
| 14:25 | HAL timebase on TIM6, FreeRTOS heap in CCM, hard-float via pre-script | Kernel owns SysTick. Keeps DMA-capable SRAM free. The CM4F port needs the FPU ABI |
| 15:20 | Device is the source of truth for sensor alarms (telemetry `rules:1`); backend only does cry + liveness for the real device | Works offline, drives the local buzzer, no duplicate alerts |
| 15:05 | Cry features band-limited to 4 kHz; YAMNet dropped for NumPy features | donateacry/FSDD are 8 kHz, so without it the model would learn bandwidth instead of crying |
| 14:47 | Wi-Fi go/no-go: **GO**. RW007 SPI port + lwIP + MQTT working on the real board | Plan B (serial bridge) not needed |
| 14:40 | Broker on host port **1884**, API on **8088** | 1883 is used by another project's container (`rg-mosquitto`). 8000 is held by Windows HTTP.sys |

## Progress log

| Time | Milestone | Note |
|---|---|---|
| 19:36 | M9 DONE | Report, README, PRD contract pointer; dev merged into main, tagged `v1.0-submission`, release with APK. Demo video left to the team |
| 19:32 | M8 DONE | 20+20 over the air (20/20, 6/20 FP), 20 e2e trials (median 2.75 s to phone), sensing, photos, tests, static analysis. Firmware 1.0.0 flashed |
| 18:43 | M7 DONE | IWDG + check-ins, broker outage with offline LOUD_SOUND delivered, 10-min soak clean, v4 model (music), adaptive gate. 3 bugs found by the tests and fixed |
| 16:25 | M6 DONE | Kotlin/Compose app built with the Gradle CLI and installed on the phone: dashboard, STALE, history/search, ack (also from the notification), settings, foreground WebSocket service |
| 16:25 | M5 DONE | Onboard ES8388 mic → I2S3 DMA (ISR→task ≤ 431 µs) → MQTT → v3 model. Live held-out test: 10/10 cries, 3/10 false alarms, median 2.7 s |
| 13:45 | — | Brief analysed. Board detected (ST-LINK V2-1, COM3). PRD + milestones created |
| 15:23 | M4 DONE | All onboard sensors + LCD + buzzer(PB0) + keys verified on hardware; 14 Unity tests; device events reach the API |
| 15:10 | M3 DONE | v2 model: episode F1 0.907, noise-robust (augmentation); v1 kept as baseline |
| 14:47 | M1 DONE | RW007 fw 2.1.0, MAC fc:58:4a:a6:e4:4a, -53 dBm. DHCP + SNTP + MQTT (auth) online |
| 14:50 | M2 DONE | Mosquitto (auth+ACL) + FastAPI/SQLite/WS + alert engine; 15/15 pytest pass; `/api/latest` shows the real device online |
| 14:25 | M0 DONE | Clean build (16 KB flash), flash OK, 168 MHz HSE, COM3 log, 2 FreeRTOS tasks, LED verified |
