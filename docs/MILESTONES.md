# Milestones and Progress Tracker — Smart Baby Monitor

Requirements: [`PRD.md`](PRD.md). **Deadline: tonight, 2026-12-15 (~23:30).** Every task runs on Renato's laptop.
Tick boxes as we go. Every milestone ends with a **git commit** and saved **evidence** (logs/screenshots in `docs/results/`).

Status key: `TODO` · `DOING` · `DONE` · `CUT` · `BLOCKED`

## Overview (clock times, 2026-12-15)

| # | Milestone | Track | Timebox | Status | Done when |
|---|---|---|---|---|---|
| M0 | Bring-up gate | Firmware | 13:50 – 14:30 | **DONE** 14:25 | Build + flash + COM3 log + LED blink from a FreeRTOS task |
| M1 | Wi-Fi spike (RW007 + lwIP + MQTT) | Firmware | 14:30 – **17:00 hard stop** | **DONE** 15:47 | Board gets DHCP on "Raemon!" and publishes to Mosquitto, **or** Plan B chosen |
| M2 | Backend skeleton + simulator | Server | 14:30 – 16:30 (interleaved) | **DONE** 15:55 | Simulator → MQTT → DB → REST/WS works with auth |
| M3 | Cry classifier + evaluation | ML | 15:30 – 18:00 (training in background) | TODO | Model trained; 20+20 unseen test report generated |
| M4 | Sensors + local UI + event logic | Firmware | 17:00 – 18:30 | TODO | Live T/RH/lux/prox/tilt on LCD + alarms + buttons + unit tests |
| M5 | Audio: ES8388 probe → cry loop | Firmware + Server | 18:30 – 19:30 | TODO | Cry clip → backend CRY event → device local alarm (board mic **or** laptop-mic node) |
| M6 | Android app | App | 17:30 – 20:30 (interleaved) | TODO | Dashboard, notification, history, ack, stale, errors on a real phone |
| M7 | Integration, resilience, metrics | All | 20:00 – 21:30 | TODO | All tasks running together; Wi-Fi drop/recover works; metrics logged |
| M8 | Test campaign + evidence | All | 21:30 – 22:30 | TODO | Every row of PRD §5.6 has saved evidence |
| M9 | Docs, demo video, tag, submit | Docs | 22:30 – 23:30 | TODO | README/report/ML doc/results pushed; `v1.0-submission` tagged; video recorded |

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

- [ ] Fix the **test set first** (source-disjoint from training): ≥20 cry, ≥20 non-cry (speech, music, household, silence). Record source, license, conditions in `ml/DATASETS.md`
- [ ] Train/val: ESC-50 `crying_baby` vs other classes (+ a second cry source). Note the class balance
- [ ] Features: YAMNet embeddings at 16 kHz (fallback: MFCC stats). Head: logistic regression
- [ ] Choose the threshold on validation (precision ≥ 0.85). Confirmation rule: 2 of 3 windows
- [ ] `ml/evaluate.py` → confusion matrix PNG, P/R/F1, FP list, failure examples → `docs/results/ml_eval.md`
- [ ] Export the model and plug it into the backend inference worker (`/infer` path + MQTT audio chunk reassembly → delete after inference)

**Evidence:** `ml_eval.md` + confusion matrix image.
**Commit:** `feat(ml): YAMNet-embedding cry classifier + evaluation report`

---

## M4 — Sensors + local UI + event logic (H4.5 – H7) · Firmware

- [ ] I²C bus 2 (PF0 SDA / PF1 SCL) with bus mutex. Scan finds 0x1E (AP3216C), 0x68/0x69 (ICM20608), 0x10/0x11 (ES8388)
- [ ] AHT21 on PE0/PE1 (verify AHT10 vs AHT21 init) → °C, %RH
- [ ] AP3216C → ambient lux + proximity (obstruction/placement only)
- [ ] ICM20608 → accel/gyro → tilt angle + "device moved" flag (device only, not the infant)
- [ ] `SensorTask` 1 s period with `vTaskDelayUntil`, error counters, fault flag
- [ ] LCD over FSMC (NE3, RS=A18, RST PD3, BL PF9). Status screen at 2 Hz
- [ ] LEDs + buzzer patterns (normal/alert/fault), keys via EXTI → queue: ACK / MUTE / TEST
- [ ] Portable `event_logic.c` (thresholds, hysteresis, confirmation, cooldown, ack/mute state machine) + **Unity tests** under `pio test -e native`
- [ ] Publish telemetry JSON every 5 s (or over Plan B)

**Evidence:** timestamped serial log with controlled changes (breath on AHT, cover the light sensor, tilt the board); unit test output; LCD photo.
**Commit:** `feat(fw): onboard sensors, LCD status UI, alarms, buttons, event logic + tests`

---

## M5 — Audio capture → cry loop (H7 – H9.5) · Firmware + Server

- [ ] Mic driver per the Day-0 decision (MAX9814→ADC+TIM+DMA, INMP441→I2S, or ES8388→I2S3), 16 kHz mono 16-bit, DMA half/full ISR → task notification (ISR priority ≥ 5)
- [ ] Ring buffer (1 s) in SRAM. Energy gate with adaptive noise floor. Overrun counter
- [ ] Send the gated 1 s window as MQTT chunks (`win_id/idx/n`). The backend reassembles, infers, then deletes the audio
- [ ] Backend applies 2-of-3 confirmation → `CRY` event → DB + WS push + `cmd.cry_state` to the device
- [ ] Device local cry alarm (LCD/LED/buzzer). Offline fallback shows "loud sound (unclassified)"
- [ ] Measure: window capture time, upload time, inference time, end-to-end latency

**Evidence:** log of one complete trial with timestamps at each hop.
**Commit:** `feat: audio acquisition, energy gate, backend cry inference loop`

---

## M6 — Android app (H5 – H10, parallel) · App

- [ ] Project: Kotlin + Jetpack Compose, OkHttp/Retrofit, ViewModel + StateFlow
- [ ] Dashboard: T/RH/lux, cry state, device online/fault, RSSI, "Last update", **STALE** badge (>30 s)
- [ ] Foreground service holding the WebSocket → notification channels: **Cry alert** (high), Environment/Device (default)
- [ ] History: chronological list, type filter, search
- [ ] Event detail + **Acknowledge** (also as a notification action)
- [ ] Settings: server URL, token, thresholds (read-only), connection test
- [ ] Error banner + retry/backoff. Nothing on the main thread. About screen with the disclaimer
- [ ] Build an APK and install it on the phone. Verify with the simulator first, then the real device

**Evidence:** screenshots of each screen + notification; APK in the release.
**Commit:** `feat(app): dashboard, alerts, history, ack, settings, stale/error states`

---

## M7 — Integration, resilience, metrics (H9.5 – H12) · All

- [ ] Final task set running together, with priorities documented (table in the report)
- [ ] Offline RAM queue (≥32 events) + reconnect with backoff + fault state on LCD/LED/status topic
- [ ] SNTP → RTC timestamps (or backend time-sync message)
- [ ] `HealthTask`: heap free/min-ever, stack HWM per task, task periods/jitter (DWT), worst ISR→task latency. IWDG with check-ins
- [ ] Sensor fault handling (unplug/fail = fault, never "OK")
- [ ] Backend device-offline alert → app notification
- [ ] 10-minute soak run: 0 audio overruns, 0 hard faults, stack margins ≥ 20 %

**Evidence:** soak log + metrics table → `docs/results/rtos_metrics.md`.
**Commit:** `feat: integration, offline queue, reconnect, health metrics, watchdog`

---

## M8 — Test campaign + evidence (H12 – H14) · All

- [ ] **ML:** 20 + 20 unseen clips evaluated offline and over the air through the real mic → confusion matrix, P/R/F1, FPs, failures
- [ ] **E2E:** 10 triggered trials → `e2e_latency.csv` (capture ts, backend ts, phone ts, delivered Y/N) + median/max
- [ ] **Sensing:** timestamped readings under controlled changes; comparison with a reference thermometer/hygrometer if available
- [ ] **RTOS:** periods, heap, stack margins, scheduling evidence
- [ ] **Resilience:** hotspot off 60 s during an alarm → fault state + local alarm → reconnect → queued events delivered
- [ ] **UI/controls:** history, stale indication, ack (app ↔ device), reset/restart, normal/alert/fault states
- [ ] **Unit tests:** `pio test -e native` + backend `pytest` outputs saved
- [ ] **Static analysis:** `pio check` report + notes on fixes/false positives

**Commit:** `test: evidence for ML, e2e latency, resilience, RTOS metrics`

---

## M9 — Docs, demo video, tag, submit (H14 – H16) · Docs

- [ ] README: overview, architecture, exact toolchain versions, setup/build/flash/monitor, backend/app run steps, secrets setup, repo layout, attribution list
- [ ] Report (`docs/report.md` → PDF): objective, architecture, **component inventory** (used / not used + why), **external module BOM + justification**, pin/wiring diagram, task/communication design, data flow, results, limitations, safety/privacy
- [ ] ML documentation: dataset provenance + licenses, approach, train/test protocol, confusion matrix, results, inference-location rationale with measured RAM/timing
- [ ] Git: explain branches/commits in the README, merge `dev` → `main`, tag **`v1.0-submission`**, push
- [ ] **Demo video** (≤ 5 min): live device, sensor changes, cry clip → phone notification, history, ack from app and button, Wi-Fi off/on recovery, fault state
- [ ] Each team member rehearses explaining their subsystem + interfaces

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
| H0 | Inference on the backend (bounded 1 s windows, energy-gated, deleted after inference) | 128 KB DMA SRAM shared with lwIP/LCD/audio. Faster, reproducible training/serving |
| H0 | Custom board manifest instead of `black_f407zg` | The brief forbids assuming an unrelated board profile |
| H0 | Mosquitto + FastAPI + SQLite in Docker Compose | Docker already installed. One command to reproduce |
| 13:55 | Network: the board joins the laptop's home Wi-Fi "Raemon!" (2.4 GHz WPA2) | No mobile load. The device only needs LAN access to the laptop backend. Fallback: Windows Mobile Hotspot (Wi-Fi Direct is supported) |
| 13:55 | Mic: no module, none to buy. Probe the onboard ES8388 first; fallback is a laptop-mic audio node | ML is evaluated on files regardless. Live capture is a documented limitation if the board has no mic |
| 13:55 | Mobile: Android SDK command-line tools + Gradle (no Android Studio IDE) | Saves ~1 GB of downloads. Still a standard Gradle project that opens in Android Studio |
| 13:55 | All work on one laptop, with Claude coding and Renato operating the hardware | Team decision |
| 14:25 | HAL timebase on TIM6, FreeRTOS heap in CCM, hard-float via pre-script | Kernel owns SysTick. Keeps DMA-capable SRAM free. The CM4F port needs the FPU ABI |
| 15:47 | Wi-Fi go/no-go: **GO**. RW007 SPI port + lwIP + MQTT working on the real board | Plan B (serial bridge) not needed |
| 15:30 | Broker on host port **1884**, API on **8088** | 1883 is used by another project's container (`rg-mosquitto`). 8000 is held by Windows HTTP.sys |

## Progress log

| Time | Milestone | Note |
|---|---|---|
| 13:45 | — | Brief analysed. Board detected (ST-LINK V2-1, COM3). PRD + milestones created |
| 15:47 | M1 DONE | RW007 fw 2.1.0, MAC fc:58:4a:a6:e4:4a, -53 dBm. DHCP + SNTP + MQTT (auth) online |
| 15:55 | M2 DONE | Mosquitto (auth+ACL) + FastAPI/SQLite/WS + alert engine; 15/15 pytest pass; `/api/latest` shows the real device online |
| 14:25 | M0 DONE | Clean build (16 KB flash), flash OK, 168 MHz HSE, COM3 log, 2 FreeRTOS tasks, LED verified |
