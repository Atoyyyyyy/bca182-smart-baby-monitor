# PRD — Smart Baby Monitoring System (BCA182 Project 1)

| | |
|---|---|
| Course | BCA182 Embedded Systems Programming — MSU-IIT, Dept. of Computer Applications |
| Brief | `BCA182 - Project 1.pdf` (100 pts) |
| Hardware | RT-Thread RT-Spark (Spark-1), STM32F407ZGT6 |
| Time budget | 1 working day (~16 h), started 2026-12-15 |
| Status tracker | [`MILESTONES.md`](MILESTONES.md) |

> **Disclaimer (required by the brief):** This is an educational prototype. It is not a medical or
> safety-certified monitor and does not replace adult supervision. It does not detect breathing,
> infant movement, or medical conditions. Testing uses a classroom fixture and prerecorded, licensed
> audio only.

---

## 1. Goal

Build an IoT prototype that, as **one reliable system**:

1. Monitors room conditions (temperature, humidity, light) and device health/placement with the onboard sensors.
2. Captures audio from a microphone and classifies **baby-crying vs non-crying**, with a confidence threshold and confirmation rule.
3. Raises **local alarms** (LCD, LEDs, buzzer) with button acknowledgement/mute.
4. Sends readings/events over the **onboard Wi-Fi** to a backend that stores them and notifies a caregiver.
5. Shows live values, alerts, history, stale-data state and acknowledgement in an **Android app**.
6. Is backed by **measured evidence**: classifier metrics, latency, RAM/stack, fault recovery.

### Definition of done for a one-day build

A working end-to-end demo that **touches every rubric line with measured evidence**, even when individual
features are minimal. Breadth with evidence beats depth in one area. See the cut list in `MILESTONES.md`.

---

## 2. Hard constraints from the brief (non-negotiable)

| # | Constraint |
|---|---|
| C1 | VS Code + PlatformIO is the build/upload/monitor workflow. `platform = ststm32`, **`framework = stm32cube`** (not `freertos`). |
| C2 | FreeRTOS is integrated as middleware inside the STM32Cube project (source + `FreeRTOSConfig.h` + IRQ priority scheme + timebase). |
| C3 | **No** RT-Thread OS, RT-Thread Studio, Arduino, ESP-IDF, or RT-Thread driver stack in the final firmware. RT-Thread BSP code can be *studied/ported* with attribution. |
| C4 | Use a verified STM32F407ZGT6 board definition or a **custom RT-Spark board manifest** (MCU, clock, flash/RAM, upload method, linker). Don't assume a Nucleo/Discovery profile. |
| C5 | Gate before full build: clean PlatformIO build, flash, serial log, LED blink, ≥1 correctly scheduled FreeRTOS task. Document this in the README. |
| C6 | Git/GitHub from the start. No `.pio/`, no secrets. Explain branches/commits; **tag the final version**. |
| C7 | External hardware only when the board can't do the job. Justify each addition in the BOM. |
| C8 | No continuous identifiable audio stored or streamed by default. Define how audio sent for inference is deleted. |
| C9 | ML test set is independent: ≥20 unseen cry + ≥20 unseen non-cry clips (speech, music, household noise, silence). |
| C10 | Android app (Android Studio, or an instructor-approved alternative). |
| C11 | Every team member can explain their subsystem. Attribute all adapted code. |

---

## 3. Board facts (pre-verified from the RT-Thread BSP — confirm on our board)

The ST-LINK V2-1 is already detected on this PC (VID 0483 / PID 374B) with **Virtual COM Port = COM3**.
PlatformIO Core 6.2.0, `ststm32` platform, `framework-stm32cubef4` (includes FreeRTOS, LwIP, FatFs, mbedTLS),
OpenOCD and `gcc-arm-none-eabi` are installed. **`pio` is not on PATH** (use
`%USERPROFILE%\.platformio\penv\Scripts\pio.exe` or the VS Code PlatformIO terminal).

Source: `RT-Thread/rt-thread` → `bsp/stm32/stm32f407-rt-spark/board/` (Kconfig, CubeMX `.ioc`, `ports/*`).
Port pin *knowledge* only, with attribution (C3).

| Resource | Part | Interface | Pins / address | Verify on Day 0 |
|---|---|---|---|---|
| MCU | STM32F407ZGT6 | — | 1 MB flash, 128 KB SRAM + 64 KB CCM (CCM is **not DMA-capable**), HSE 8 MHz → 168 MHz, LSE 32.768 kHz | — |
| Console | ST-LINK V2-1 VCP (COM3) | USART1 | PA9 TX, PA10 RX | Logs appear on COM3 (else find the board's separate USB-UART port) |
| Temp/RH | **AHT21** per BSP (brief says AHT10) | I²C (bit-bang in BSP) | SCL **PE0**, SDA **PE1**, addr 0x38 | Chip marking. Init cmd differs: AHT10 `0xE1`, AHT2x `0xBE` |
| Light/proximity | AP3216C | I²C bus shared w/ IMU + codec | SCL **PF1**, SDA **PF0** (these are HW I2C2 pins), addr 0x1E | ACK on scan |
| IMU | ICM20608 | same bus | addr 0x68/0x69 | WHO_AM_I = 0xAF |
| Audio codec | ES8388 (BSP has `drv_mic.c` record path) | I²C control (same bus) + I2S3 full-duplex RX, DMA1 Stream2 | I2S pins: read schematic | **Is there an onboard mic or mic/line jack?** (see §6.2) |
| Wi-Fi | **RW007** | **SPI2**: SCK PB13, MISO PC2, MOSI PC3; CS **PF10**; INT/BUSY **PG11**; RST **PG15** (BOOT0 = SCK, BOOT1 = CS sampled at reset) | Module boots, responds over SPI |
| SPI flash | W25Q64 or W25Q128 (BSP docs disagree) | SPI2 (shared with RW007 → bus mutex) | CS: schematic | JEDEC ID read |
| LCD 240×240 | ST7789-class | FSMC 8080 8-bit, Bank1 **NE3 (PG10)**, RS = **A18 (PD13)**, NOE PD4, NWE PD5, D0–D7 = PD14, PD15, PD0, PD1, PE7–PE10; RST **PD3**; backlight **PF9** (TIM14_CH1 PWM) | Text renders |
| RGB matrix | 19 × WS2812B | TIM3_CH2 PWM + DMA on **PA7**, enable **PF2** | Optional |
| LEDs | LED_R **PF12**, LED_B **PF11** | GPIO | Active level |
| Keys | UP **PC5** (wake), DOWN **PC1**, LEFT **PC0**, RIGHT **PC4** | GPIO/EXTI | Pull-up/active level |
| Buzzer | ? | GPIO/PWM | **Find in schematic** |
| Storage | TF card (SDIO PC8–PC12, PD2); I²C EEPROM (soft-I2C1 PB8/PB9) | — | Optional |
| Not used (justify in inventory) | RS485 (UART6), CAN1, USB OTG FS, ENC28J60 Ethernet header (SPI1), extra ADC header pins | — | — |

---

## 4. Architecture

```
┌──────────────────────── RT-Spark (STM32F407, FreeRTOS) ────────────────────────┐
│ AHT21 ─┐                                                                         │
│ AP3216C├─ SensorTask (1 s) ──► stateMutex/sensorQ ──► EventMgrTask ──► uiQ ──► UiTask
│ ICM20608┘                                             (thresholds,      │   LCD / LEDs /
│ Mic ─ DMA(½/full ISR) ─notify─► AudioTask (16 kHz,   debounce, alarm    │   buzzer / matrix
│                         energy gate, 1 s windows) ─► netQ  state machine)◄── keys (EXTI→Q)
│                                                        │                        │
│ NetTask (RW007 SPI2 ↔ lwIP ↔ MQTT client) ◄────────── netQ (telemetry, events,  │
│   reconnect, offline RAM queue, SNTP→RTC)              audio chunks)            │
│ LogTask (UART1 → COM3)   HealthTask (heap, stack HWM, IWDG, task check-ins)      │
└──────────────────────────────────┬───────────────────────────────────────────────┘
                                   │ Wi-Fi, MQTT (username/password, ACL)
┌──────────────────────────────────▼──────── Laptop backend (Docker Compose) ─────┐
│ Mosquitto ──► FastAPI worker: store (SQLite) · cry inference · alert rules/debounce│
│               REST /api/*  +  WebSocket /ws  (Bearer token)                       │
└──────────────────────────────────┬───────────────────────────────────────────────┘
                                   │ HTTP + WebSocket over LAN
                         Android app (Kotlin/Compose): dashboard · alerts · history · ack · settings
```

**Data flow.** Sensors and mic are sampled on the device. Telemetry is published every 5 s. When the
audio energy gate triggers, a **bounded 1 s window** goes to the backend for inference. The backend
classifies it, applies the confirmation rule, stores the event, pushes it to the app, and sends a
`cry_state` back to the device for its local alarm.

### MQTT topic contract (draft)

> **Superseded.** The implemented contract (topic names, QoS, exact payload fields, the `BMA1` audio header and
> the `cmd` messages) is in [`report.md` §8.1](report.md#81-backend-backend-docker-compose-up--d). Differences from this draft: events
> use upper/lower-case type names as listed there, audio chunks carry 500 samples each at 8 kHz, and there is an
> extra `heartbeat` topic.

| Topic | Dir | Payload (JSON unless noted) |
|---|---|---|
| `babymon/{dev}/telemetry` | dev→srv | `{ts, t_c, rh, lux, prox, ax, ay, az, tilt_deg, moved, rssi, heap_free, uptime_s}` every 5 s |
| `babymon/{dev}/event` | dev→srv | `{ts, type: env_alarm\|device_moved\|obstructed\|fault\|ack\|loud_sound, detail, seq}` |
| `babymon/{dev}/audio` | dev→srv | binary chunks: header `{win_id, idx, n, sr, ts}` + PCM16 |
| `babymon/{dev}/status` | dev→srv | `online`/`offline` (retained, LWT) + fault flags |
| `babymon/{dev}/cmd` | srv→dev | `{cry_state, prob, event_id}`, `{ack: event_id}`, `{thresholds:{…}}` |

---

## 5. Functional requirements

Priority: **P0** = must have for the demo/rubric. **P1** = should have. **P2** = only if time remains.
Pts = rubric criterion it feeds.

### 5.1 Setup and system design (15 pts design · 5 pts docs)

| ID | Requirement | Pri |
|---|---|---|
| SYS-1 | Git repo with `firmware/`, `backend/`, `ml/`, `app/`, `docs/`. `.gitignore` excludes `.pio/`, `secrets.h`, `.env`, datasets, the course PDF | P0 |
| SYS-2 | Custom board manifest `firmware/boards/rt_spark_f407zg.json` (STM32F407ZGT6, 168 MHz, 1 MB/192 KB, `stlink` upload, OpenOCD target) | P0 |
| SYS-3 | `platformio.ini`: `framework = stm32cube`, custom HAL conf, FreeRTOS lib, `monitor_port = COM3`, `env:native` for unit tests | P0 |
| SYS-4 | Component inventory table (every onboard resource: used / not used + reason) + BOM for external parts with justification | P0 |
| SYS-5 | Pin map + wiring diagram for the external mic (if any) | P0 |

### 5.2 Firmware — STM32Cube HAL + FreeRTOS (25 pts)

| ID | Requirement | Pri |
|---|---|---|
| FW-1 | Clock 168 MHz from HSE. HAL timebase on **TIM6** (SysTick belongs to FreeRTOS). NVIC group 4; ISRs that call `FromISR` APIs have priority ≥ `configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY` (5). The BSP mic DMA uses priority 0, so **change it** | P0 |
| FW-2 | Tasks: `SensorTask`, `AudioTask`, `NetTask`, `EventMgrTask`, `UiTask`, `LogTask`, `HealthTask`, each with a documented priority/period/stack | P0 |
| FW-3 | IPC: queues (sensor→event, event→ui, →net), mutex on shared I²C bus + SPI2 bus + state struct, task notifications from DMA/EXTI ISRs, software timers (buzzer pattern, stale/watchdog) | P0 |
| FW-4 | Drivers (HAL, ported with attribution): AHT21, AP3216C, ICM20608, LCD (FSMC), LEDs, keys, buzzer | P0 |
| FW-5 | Local UI: LCD shows T/RH/lux, cry state, Wi-Fi/MQTT status, last-sync time, alarm banner. LED/buzzer patterns for **normal / alert / fault** | P0 |
| FW-6 | Buttons: ACK (silences the current alarm, sends ack event), MUTE (timed mute), TEST (self-test beep/LEDs). No uncontrolled repeating alarms: re-alert cooldown | P0 |
| FW-7 | Alert rules with hysteresis: temp outside 20–28 °C, RH outside 30–70 %, device moved/tilted > 30°, proximity obstruction > N s, sensor/Wi-Fi/broker fault. Thresholds live in one config header; P1: updatable over `cmd` | P0 |
| FW-8 | Wi-Fi: RW007 over SPI2 + lwIP + lwIP MQTT client (port from the Apache-2.0 `rw007` package). Auto-reconnect with backoff, **fault state exposed** on LCD/LED/status topic | P0 |
| FW-9 | Offline handling: RAM ring buffer of essential events (≥32), timestamped, flushed after reconnect. P2: persist to SPI flash/TF | P0 / P2 |
| FW-10 | Time: SNTP → RTC (LSE). All messages carry epoch ms. Unsynced flag before the first sync | P1 |
| FW-11 | Metrics: free heap / min-ever heap, per-task stack high-water mark, measured task periods/jitter (DWT cycle counter), worst latency DMA-ISR→AudioTask. Printed every 10 s and published in telemetry | P0 |
| FW-12 | IWDG kicked by `HealthTask` only when all tasks have checked in | P1 |
| FW-13 | Fault responses: sensor read fail → retry, then fault flag (never "room OK"). Queue full → count drops and log. Broker down → offline queue | P0 |

### 5.3 Audio and ML pipeline (20 pts)

| ID | Requirement | Pri |
|---|---|---|
| ML-1 | Acquire mic audio at **16 kHz, 16-bit mono** via DMA double buffer (512-sample halves) in SRAM (not CCM). Documented format/buffering. Fall back to 8 kHz if the RAM budget fails | P0 |
| ML-2 | On-device **energy gate** (RMS over 64 ms frames above an adaptive noise floor) decides when a 1 s window is worth sending. No audio leaves the device otherwise (privacy) | P0 |
| ML-3 | **Inference location: backend** (justified by measurements: 32 KB per window + lwIP + LCD on 128 KB DMA-capable SRAM, and model size). Document RAM, timing, throughput, latency, privacy trade-off. P2: on-device log-mel features to avoid sending PCM | P0 |
| ML-4 | Model: pretrained **YAMNet** embeddings (Apache-2.0) → logistic-regression head, cry vs non-cry. Fallback: MFCC stats + scikit-learn. Cite everything | P0 |
| ML-5 | Data: train/val from ESC-50 (`crying_baby` vs 49 other classes) plus another cry source. **Test set from sources/recordings not used in training**: ≥20 cry, ≥20 non-cry (speech, music, household, silence). Report source, license, class balance, counts, conditions | P0 |
| ML-6 | Threshold chosen on the **validation** PR curve (target precision ≥ 0.85). Confirmation: **≥2 of the last 3 windows** positive → `CRY` event; 60 s re-notify cooldown unless acknowledged | P0 |
| ML-7 | Evaluation report: confusion matrix, precision, recall, F1, false-positive count, failure examples. Includes an over-the-air test: clips played through a speaker into the real mic | P0 |
| ML-8 | Privacy: audio windows are processed in memory and **deleted immediately after inference** (never written to DB). Only `{prob, label, ts}` is stored | P0 |
| ML-9 | Offline fallback: without the backend, the device raises a local **"loud sound (unclassified)"** indication, never "cry" | P1 |

### 5.4 Backend and connectivity (part of 20 pts)

| ID | Requirement | Pri |
|---|---|---|
| BE-1 | `docker compose up` starts Mosquitto (`allow_anonymous false`, password file, ACL per device) + FastAPI service | P0 |
| BE-2 | SQLite tables: `readings`, `events` (type, severity, prob, ts, ack_ts, ack_by), `device_status`, `acks` | P0 |
| BE-3 | Inference worker: reassemble chunks → YAMNet → head → confirmation rule → event → publish `cmd.cry_state` → drop audio | P0 |
| BE-4 | REST (Bearer token): `GET /api/latest`, `GET /api/readings?from&to`, `GET /api/events?type&q&from&to`, `POST /api/events/{id}/ack`, `GET /api/settings`, `GET /api/health`. `WS /ws` pushes new events/readings | P0 |
| BE-5 | Alert engine debounce: cry (confirmation + cooldown), environment (hysteresis + 5 min repeat), device offline (LWT + no telemetry for 30 s) | P0 |
| BE-6 | Simulator script publishes fake telemetry/events so the app and backend can be built before the firmware is ready | P0 |
| BE-7 | Secrets only in `.env` / `secrets.h` (gitignored, `*.example` committed) | P0 |
| BE-8 | TLS: MQTT 8883 + HTTPS via a reverse proxy. Device TLS (mbedTLS) only if RAM allows, otherwise documented as a measured limitation | P2 |
| BE-9 | pytest: alert/debounce rules, chunk reassembly, API auth | P0 |

### 5.5 Android app (part of 20 pts)

| ID | Requirement | Pri |
|---|---|---|
| APP-1 | Dashboard: temp, RH, light, cry state, device online/fault, Wi-Fi RSSI, **"Last update hh:mm:ss"** and a **STALE** badge when data is older than 30 s | P0 |
| APP-2 | High-priority notification channel "Cry alert", clearly labelled ("Possible baby crying detected — 14:03:22, confidence 0.91"). Separate channel for environment/device faults | P0 |
| APP-3 | History: chronological list of events + readings, filter by type, text search | P0 |
| APP-4 | Acknowledge from the notification action and from event detail → `POST /ack` → reflected on the device | P0 |
| APP-5 | Settings: server URL, token, read-only view of the current alert thresholds, connection test | P0 |
| APP-6 | Robust errors: network calls off the main thread, error banner ("Can't reach server — showing data from 14:01"), retry/backoff, never freezes | P0 |
| APP-7 | Live updates via a WebSocket in a foreground service (so alerts arrive with the app in the background). P2: FCM | P0 / P2 |
| APP-8 | Accessible UI: readable contrast, text labels plus colour, disclaimer on the About screen | P0 |

### 5.6 Testing, reliability, safety (15 pts) — required evidence

| Test area | Minimum evidence (from brief) | How we'll produce it |
|---|---|---|
| Audio classification | ≥20 unseen cry + ≥20 non-cry, confusion matrix, P/R/F1, FPs, failures | `ml/evaluate.py` → `docs/results/ml_eval.md` + PNG |
| End-to-end notification | ≥10 triggered trials, capture→notification time, success/fail | Play cry clip → device → phone. Device ts (SNTP), backend ts, app receive ts logged → `docs/results/e2e_latency.csv` |
| Onboard sensing | Live timestamped T/RH, light, proximity, motion/tilt with controlled changes | Serial log + DB export: breath on AHT, cover/torch on AP3216C, hand near sensor, tilt board. Compare with a reference thermometer/phone if available |
| Real-time firmware | Concurrent tasks, periods, scheduling, heap, stack margins | `HealthTask` log table + screenshot of the task list |
| Connectivity/resilience | Wi-Fi off/on, status, reconnect, local alerts, post-recovery events | Hotspot off for 60 s during an alarm → fault state → reconnect → queued events arrive |
| UI and controls | History, stale data, ack, reset/restart, normal/alert/fault | Video segments |
| Unit tests | Event logic / data handling | `pio test -e native` (Unity) on the portable `event_logic.c` + backend pytest |
| Static analysis | Findings | `pio check` (cppcheck) report + fixes |

---

## 6. Key decisions and fallbacks

### 6.1 Wi-Fi (highest technical risk)
- **Plan A:** Port RW007 SPI host driver (Apache-2.0, RT-Thread `rw007` package) to HAL SPI2 + FreeRTOS, feed frames to **lwIP** (`framework-stm32cubef4/Middlewares/Third_Party/LwIP`), use lwIP's built-in MQTT client. Timebox: **3 h** spike right after the bring-up gate.
- **Go/no-go at end of spike:** must have DHCP lease + TCP connect to the broker.
- **Plan B (fallback, documented as a limitation):** Device publishes the same JSON over USART1 (ST-LINK VCP) and `backend/serial_bridge.py` forwards it to MQTT. This keeps the rest of the system demoable but **loses onboard-Wi-Fi credit**. Keep working on Plan A if time remains.

### 6.2 Microphone (decide on Day 0)
- **Check first:** whether the board's ES8388 codec has an onboard mic or mic/line jack. If so, it's "existing board resource first", but the brief explicitly expects an *external* microphone, so record the decision and rationale.
- **External options, in order of preference:**
  - Analog **MAX9814** (AGC) → ADC1 + TIM-triggered DMA. Easiest wiring, no bus conflicts.
  - **INMP441** I²S → I2S3. Can't share it with the ES8388.
  - **MAX4466** analog.
- Document sample rate, buffering, gain/noise handling and the BOM justification either way.

### 6.3 Inference on backend
Justified with measured numbers (RAM map from the build, window timing, upload time). Note the privacy cost and mitigate it with the energy gate, bounded windows, and immediate deletion.

### 6.4 Mobile stack
Kotlin + Jetpack Compose in **Android Studio** (the default the brief names). Android Studio and a JDK are **not installed yet**, so start the download immediately. Alternative (Expo/React Native, Node is installed) **only with instructor approval**.

### 6.5 Security baseline
MQTT auth + per-device ACL, API Bearer token, no secrets in git, isolated network (phone hotspot), audio never persisted. TLS is P2 with a documented RAM rationale.

---

## 7. Non-functional requirements and budgets

| Item | Target |
|---|---|
| RAM (128 KB SRAM) | Audio ring 32 KB + DMA 2 KB, lwIP pools ≤ 30 KB, FreeRTOS heap ≤ 40 KB, keep ≥ 15 % free. Non-DMA buffers/stacks may use CCM |
| Audio | No DMA overruns in a 10 min run (counter = 0) |
| Sensor period | 1 s ± 5 % jitter. Telemetry 5 s |
| Capture→phone notification | ≤ 5 s median, ≤ 10 s worst (10 trials) |
| Stale threshold | Data > 30 s old is shown as STALE in the app and LCD |
| Reconnect | Wi-Fi/MQTT reconnect ≤ 30 s after AP returns. 0 essential events lost (≤ queue size) |
| Stack margin | Every task's high-water mark ≥ 20 % of its stack |

---

## 8. Risks

| Risk | L | I | Mitigation |
|---|---|---|---|
| RW007 SPI + lwIP port takes too long | High | High | 3 h timebox, Plan B serial bridge, backend simulator so other work isn't blocked |
| No suitable mic on hand | Med | High | Decide in the first hour. Buy MAX9814/INMP441 locally or use the ES8388 path |
| Android Studio install/emulator time | Med | Med | Start the download now. Test on a physical phone via USB debugging |
| FreeRTOS IRQ priority mistakes (hard faults) | Med | High | Set the priority scheme in FW-1 from the start. `configASSERT` on |
| RAM exhaustion (audio + lwIP) | Med | High | Measure from the `.map` file early. 8 kHz fallback. Move stacks to CCM |
| Shared I²C bus (AP3216C/ICM/ES8388) and SPI2 (RW007/flash) races | Med | Med | One mutex per bus, owned by drivers |
| Classifier overfits or test leakage | Med | High | Source-disjoint test set fixed **before** training. Report failures honestly |
| Campus Wi-Fi captive portal / 5 GHz | High | High | Use a phone hotspot (2.4 GHz, WPA2) for the board, laptop and phone |
| One-day scope | High | High | Strict milestone timeboxes and cut list. Evidence captured as we go, not at the end |

---

## 9. Rubric traceability

| Criterion (pts) | Covered by |
|---|---|
| System design and component justification (15) | SYS-2, SYS-4, SYS-5, §3, §4, report |
| STM32Cube HAL + FreeRTOS firmware (25) | FW-1 … FW-13 |
| Baby-cry ML pipeline (20) | ML-1 … ML-9 |
| Backend, connectivity, mobile app (20) | FW-8, BE-1 … BE-9, APP-1 … APP-8 |
| Testing, reliability, safety (15) | §5.6, FW-11, FW-13, disclaimer, privacy |
| Documentation and reproducibility (5) | README, `docs/`, Git history, tag `v1.0-submission` |

---

## 10. Answers and remaining open items (updated 2026-12-15 14:25)

| Question | Answer |
|---|---|
| Team | Renato G. Beroy, Sherie Grace L. Lupoz, Mary Grace V. Soronio. All work done on one laptop |
| Deadline | Tonight, 2026-12-15 |
| Network | Home Wi-Fi **"Raemon!"**: 2.4 GHz, channel 1, WPA2-Personal, no captive portal. Laptop/backend at 192.168.1.6. No mobile data needed |
| Mobile stack | Android SDK command-line tools + Gradle 8.10.2 + JDK 17 (installed). Kotlin/Compose project, Android Studio-compatible |
| Microphone | **None available, none to buy.** M5 first probes the onboard ES8388 record path (I2S3 + DMA) for a real mic signal. If there's no signal, a **laptop-mic audio node** (Python) sends bounded 1 s windows over MQTT, documented as a limitation against "external microphone" |
| Console | **Verified:** USART1 (PA9/PA10) = ST-LINK VCP = COM3 |
| Clock | **Verified:** HSE 8 MHz starts; SYSCLK = 168 MHz |
| LEDs | **Verified:** PF12 red + PF11 green are one bi-colour LED, active-low (red+green = yellow) |
| Still open | Buzzer pin · AHT10 vs AHT21 · W25Q64 vs W25Q128 · onboard mic presence · Windows "Public" network profile blocking inbound ports |
