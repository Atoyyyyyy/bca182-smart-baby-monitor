# Smart Baby Monitoring System — RT-Spark (STM32F407) + FreeRTOS

BCA182 Embedded Systems Programming — Project 1, MSU-IIT College of Computer Studies.
Team: **Renato G. Beroy**, **Sherie Grace L. Lupoz**, **Mary Grace V. Soronio**.

> **Educational prototype only.** It is not a medical or safety-certified monitor and does not replace
> adult supervision. It does not detect breathing, infant movement or medical conditions.
> All tests use a classroom fixture and prerecorded, licensed audio.

An IoT baby-monitor prototype:
- The RT-Thread **RT-Spark** board runs **STM32Cube HAL + FreeRTOS** firmware, built with **PlatformIO**. It reads room conditions, raises local alarms and talks to a backend over Wi-Fi.
- The backend classifies **baby-cry vs non-cry** audio, stores events and notifies an **Android app**.

| Doc | Purpose |
|---|---|
| [`docs/BCA182_Project1_Laboratory_Report.docx`](docs/BCA182_Project1_Laboratory_Report.docx) ([PDF](docs/BCA182_Project1_Laboratory_Report.pdf)) | **Laboratory report** submitted to the course (Word and PDF) |
| [`docs/report.md`](docs/report.md) | **Project report** (architecture, inventory, BOM, pins, tasks, ML, results, limitations) |
| [`docs/PRD.md`](docs/PRD.md) | Requirements, architecture, verified board pin map, decisions |
| [`docs/MILESTONES.md`](docs/MILESTONES.md) | Milestones and progress tracker |
| `docs/results/` | Test evidence (logs, metrics, ML evaluation) |

**Results at a glance** (details and raw logs in `docs/results/`):

- **Cry detection over the air:** 20 + 20 held-out clips played into the board's own microphone gave 20/20
  cries alerted and 6/20 false alarms. Offline held-out test: 98/107 cries, 8/193 false alarms.
- **Cry sound → phone notification:** median 2.75 s, worst 7.7 s, 20/20 delivered.
- **Firmware soak (10 min):** 0 audio DMA overruns, 0 failed MQTT publishes, 0 resets, stack margin ≥ 41 %,
  DMA ISR → task ≤ 22 µs.
- **Recovery:** watchdog reset after a deliberately hung task. During a 60 s broker outage, loud-sound events
  are queued on the board and delivered after reconnect.

## Repository layout

```
firmware/   PlatformIO project (framework = stm32cube) + FreeRTOS kernel in lib/FreeRTOS
backend/    Docker Compose: Mosquitto (auth) + FastAPI/SQLite + cry inference + alert engine
ml/         Dataset scripts, training and evaluation of the cry classifier
android/    Android app (Kotlin + Jetpack Compose, Gradle CLI build, no Android Studio needed)
docs/       PRD, milestones, report, results/evidence
```

## Build environment (exact versions)

| Tool | Version |
|---|---|
| OS | Windows 11 Home (10.0.26300) |
| VS Code + PlatformIO IDE extension | VS Code 1.106.2, PlatformIO IDE 3.3.4 |
| PlatformIO Core | 6.2.0 |
| Platform `ststm32` | 20.0.0 |
| Framework `framework-stm32cubef4` | 1.28.3 (STM32CubeF4) |
| Toolchain | GNU Arm Embedded `arm-none-eabi-gcc` 7.2.1 (7-2017-q4-major) |
| Uploader/debugger | OpenOCD (`tool-openocd`) via onboard ST-LINK V2-1 |
| FreeRTOS kernel | V10.3.1 (from STM32CubeF4 1.28.3, MIT), port `GCC/ARM_CM4F`, `heap_4` |
| Backend | Docker 29.10.1 (Compose), Python 3.11 image |
| Android | JDK 17 (Temurin), Android SDK platform 35, build-tools 35.0.0, Gradle 8.10.2 |

## Firmware: build, flash, monitor

1. Install VS Code + the PlatformIO IDE extension. Open the `firmware/` folder.
2. Copy `firmware/include/secrets.h.example` → `firmware/include/secrets.h` and fill in the Wi-Fi/MQTT credentials. This file is gitignored.
3. Connect the RT-Spark's ST-LINK USB port. Windows shows *STMicroelectronics STLink Virtual COM Port*. Set `monitor_port` in `platformio.ini` to that port (COM3 on our machine).
4. Build, upload and monitor, either from the PlatformIO toolbar or the CLI:

```bash
cd firmware
pio run -e rt_spark                 # build
pio run -e rt_spark -t upload       # flash through ST-LINK (OpenOCD)
pio device monitor -e rt_spark      # 115200 8N1, timestamps, log to firmware/logs/
```

The `pio` CLI isn't on PATH by default on Windows. Use the PlatformIO terminal in VS Code, or
`%USERPROFILE%\.platformio\penv\Scripts\pio.exe`.

### How FreeRTOS is integrated (`framework = stm32cube`, not `freertos`)
- **Kernel:** sources are vendored in `firmware/lib/FreeRTOS`. The project config is `firmware/include/FreeRTOSConfig.h`.
- **Interrupts and timers:** SysTick, PendSV and SVC belong to the kernel. The HAL timebase moves to **TIM6** (`src/hal_timebase_tim6.c`). NVIC priority group 4. ISRs that call `…FromISR()` use priority ≥ 5 (`configMAX_SYSCALL_INTERRUPT_PRIORITY`).
- **Hardware FPU:** `scripts/fpu_flags.py` adds `-mfloat-abi=hard -mfpu=fpv4-sp-d16`, which the stm32cube builder doesn't set and the CM4F port needs.
- **Handler linking:** `lib_archive = no` makes the port's `SVC_Handler`/`PendSV_Handler`/`SysTick_Handler` override the weak startup symbols.
- **Heap placement:** the FreeRTOS heap (56 KB) lives in **CCM RAM**, leaving the DMA-capable 128 KB SRAM for DMA buffers, Wi-Fi and audio.

### Custom board manifest
`firmware/boards/rt_spark_f407zg.json` describes the STM32F407ZGT6: 1 MB flash, 128 KB SRAM (plus 64 KB CCM via the linker script), 168 MHz from an 8 MHz HSE, ST-LINK upload, OpenOCD `stm32f4x` target. The clock tree is set up in `src/main.c` (PLLM 8, N 336, P 2, Q 7), with an HSI fallback.

### Bring-up gate evidence (M0)
`docs/results/m0/serial_boot_log.txt`:
```
[     0.001] boot   babymon-rtspark 0.1.0-m0 (Dec 15 2026 14:19:33)
[     0.007] boot   SYSCLK=168000000 Hz source=HSE 8MHz, FreeRTOS V10.3.1, heap=57344 B in CCM
[     0.015] boot   starting scheduler
[     2.019] health uptime=2s period=2000ms heap_free=53128 heap_min=53128 hwm(blink)=131 hwm(health)=281
```
The status LED (one red/green bi-colour LED, active-low) cycles red → green → yellow → off from `BlinkTask`.

## Backend: broker, API, inference (Docker)

```bash
cd backend
cp .env.example .env                 # set every password and a long random API_TOKEN (gitignored)
bash tools/make_passwd.sh            # builds mosquitto/config/passwd from .env (gitignored)
docker compose up -d --build         # Mosquitto on host port 1884, API on 8088
curl localhost:8088/api/health
```

- **Device credentials:** `firmware/include/secrets.h` needs the Wi-Fi SSID/password, the laptop's LAN IP and
  `MQTT_PASSWORD` equal to `MQTT_DEVICE_PASSWORD`.
- **Without the board:** `python backend/tools/simulate_device.py` publishes fake telemetry and events.
- **Backend tests:** `docker compose run --rm --no-deps api python -m pytest -q /srv/tests` (16 tests). See
  `docs/results/m8/pytest_output.txt` for the exact command with the test volume.
- **Ports:** 1884 and 8088 are used because 1883 and 8000 were taken on our laptop.

## Cry classifier (ML)

```bash
bash ml/fetch_data.sh                                              # ESC-50, donateacry, FSDD, music (gitignored)
cd backend
docker compose --profile ml run --rm trainer sh -c "pip install -q soundfile==0.12.1 && python /ml/music_testset.py"
docker compose --profile ml run --rm trainer python /ml/train.py   # ~2.5 min, writes ml/models + docs/results
docker compose restart api                                         # the API loads the model at start-up
```

- **Outputs:** `train.py` is seeded and deterministic. It writes `docs/results/ml_eval.md` (data, split, CV,
  threshold, confusion matrices, failures, iteration history v1→v4) and `ml_metrics.json`.
- **Music test:** `ml_eval_music.md` covers the test-only music clips.
- **Live test:** `backend/tools/live_audio_test.py` plays held-out clips through the laptop speaker into the
  board's microphone and reads the alerts back from the API (`m5_live_audio.md`, `m8_live_audio.md`).

## Android app

A standard Gradle project in `android/` (Kotlin + Jetpack Compose). It opens in **Android Studio** as is; we
built it with the Gradle wrapper and the SDK command-line tools.

```bash
cd android
export JAVA_HOME=<JDK 17>  ANDROID_HOME=<Android SDK with platform 35, build-tools 35.0.0>
./gradlew assembleDebug             # -> app/build/outputs/apk/debug/app-debug.apk
```

- **Setup:** install the APK (the GitHub release has a build), then open **Settings**, enter the server URL
  (`http://<laptop-ip>:8088`) and the API token from `backend/.env`, and tap **Test**.
- **Notifications:** the app keeps a foreground service with a WebSocket for alerts. Allow notifications when
  asked.

## Results and documents

| Document | Content |
|---|---|
| [`docs/report.md`](docs/report.md) | Project report: architecture, component inventory, BOM, pin map, task design, ML, results, limitations, privacy |
| [`docs/results/ml_eval.md`](docs/results/ml_eval.md) | ML evaluation (offline held-out test, music, board recordings, iteration history) |
| [`docs/results/m8_live_audio.md`](docs/results/m8_live_audio.md) | 20 + 20 held-out clips over the air through the board microphone |
| [`docs/results/rtos_metrics.md`](docs/results/rtos_metrics.md) | 10-min soak, task table, watchdog test, broker-outage test, memory map |
| `docs/results/e2e_latency.csv` | Cry sound → backend → phone notification latency per trial |
| `docs/results/m*/` | Raw serial logs and test outputs per milestone |

## Git workflow

| Branch / tag | Purpose |
|---|---|
| `main` | Stable states only: the M0 bring-up gate, then the final merge of `dev` |
| `dev` | Integration branch. One commit per milestone (M0 … M9), each with its evidence in `docs/results/` |
| **`v1.0-submission`** | Tag on `main` marking the submitted version (firmware 1.0.0, model v4, app 1.0). The GitHub release of the same name has the APK |

How to read the history: `git log --oneline dev`. Each commit says which milestone it closes and what was
measured. Bugs found by the tests are separate `fix:` commits that describe the failure and the fix.
Commits follow `type(scope): summary` (`feat`, `fix`, `test`, `docs`). No feature branches were needed: all
work happened on one laptop in one day, and risky changes were checked on the board before each commit.
Secrets (`secrets.h`, `.env`, password files), build output (`.pio/`, `build/`), datasets (`ml/data/`) and the
course PDF are gitignored.

## Demo

The demo video is recorded by the team and submitted with the project. `backend/tools/demo_run.sh` is an optional
spoken script (cues, cry clips, server off/on) for a one-person recording.

## Attribution
- **FreeRTOS Kernel V10.3.1:** © Amazon.com, Inc., MIT License, via STM32CubeF4.
- **STM32CubeF4 HAL/CMSIS and templates:** © STMicroelectronics, BSD-3-Clause.
- **Board pin knowledge:** from the RT-Thread `stm32f407-rt-spark` BSP (Apache-2.0). Only pin facts were taken; no RT-Thread code is used in the firmware.
