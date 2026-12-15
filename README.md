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
| [`docs/PRD.md`](docs/PRD.md) | Requirements, architecture, verified board pin map, decisions |
| [`docs/MILESTONES.md`](docs/MILESTONES.md) | Milestones and progress tracker |
| `docs/results/` | Test evidence (logs, metrics, ML evaluation) |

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

## Git workflow

| Branch | Purpose |
|---|---|
| `main` | Stable, demo-ready states only. The submission is tagged `v1.0-submission` |
| `dev` | Integration branch. Each milestone merges here, then into `main` |
| `feature/*` | Optional short-lived branches for risky work, e.g. `feature/rw007-wifi` |

Commits follow `type(scope): summary`, e.g. `feat(fw): …`, `test: …`, `docs: …`.
Secrets (`secrets.h`, `.env`, password files), build output (`.pio/`, `build/`) and datasets are gitignored.

## Attribution
- **FreeRTOS Kernel V10.3.1:** © Amazon.com, Inc., MIT License, via STM32CubeF4.
- **STM32CubeF4 HAL/CMSIS and templates:** © STMicroelectronics, BSD-3-Clause.
- **Board pin knowledge:** from the RT-Thread `stm32f407-rt-spark` BSP (Apache-2.0). Only pin facts were taken; no RT-Thread code is used in the firmware.
