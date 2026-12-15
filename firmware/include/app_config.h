#ifndef APP_CONFIG_H
#define APP_CONFIG_H
/* All tunables in one place (FW-7). Thresholds are mirrored in docs/PRD.md section 5. */

#define FW_NAME     "babymon-rtspark"
#define FW_VERSION  "0.6.0-m7"

/* Backend broker TCP port on the laptop (host side of docker compose mapping 1884->1883) */
#define MQTT_BROKER_PORT  1884

/* ---- Task priorities (higher = more urgent; configMAX_PRIORITIES = 7, timer task = 6) ----
 *   audio 5 > wifi_xfer 4 (net/rw007.c) > net 3 (net/net_task.c) = eventmgr 3 > sensor 2 = ui 2 = audio_tx 2 > health 1 */
#define PRIO_AUDIO      5
#define PRIO_AUDIO_TX   2
#define PRIO_EVENT      3
#define PRIO_SENSOR     2
#define PRIO_UI         2
#define PRIO_HEALTH     1

/* ---- Task stack sizes (words) ---- */
#define STACK_EVENT     1024
#define STACK_SENSOR    512
#define STACK_UI        640
#define STACK_HEALTH    512
#define STACK_AUDIO     384
#define STACK_AUDIO_TX  384

/* ---- Periods (ms) ---- */
#define SENSOR_PERIOD_MS     100
#define UI_PERIOD_MS         50
#define TELEMETRY_PERIOD_MS  5000
#define HEALTH_PERIOD_MS     10000

/* ---- Queues / buffers ---- */
#define APP_QUEUE_LEN   16
#define EVQ_LEN         32      /* offline event ring buffer (FW-9: >= 32) */
#define EV_JSON_MAX     256

/* ---- Alert thresholds (FW-7) ---- */
#define TEMP_LOW_C        20.0f
#define TEMP_HIGH_C       28.0f
#define TEMP_HYST_C       0.5f
#define RH_LOW            30.0f
#define RH_HIGH           70.0f
#define RH_HYST           2.0f
#define TILT_LIMIT_DEG    30.0f
#define PROX_OBSTRUCT     800u      /* AP3216C PS raw, 0..1023 */
#define OBSTRUCT_MS       10000u
#define MOTION_GYRO_DPS   30.0f
#define MOTION_ACC_G      0.15f
#define SENSOR_FAULT_AFTER 3        /* consecutive invalid 1 Hz samples -> fault */
#define SENSOR_REINIT_AFTER 5       /* consecutive failed reads -> re-init the sensor */

/* ---- Local alarm ---- */
#define ALARM_COOLDOWN_MS   60000u  /* same source will not re-ring within 60 s unless ACKed */
#define MUTE_MS             300000u /* MUTE key: 5 min */
#define CRY_DISPLAY_HOLD_MS 120000u /* "CRYING" banner auto-clears after 2 min without a new event */
#define BUZZER_HZ           2700u

/* ---- Audio (onboard ES8388 microphone) ---- */
#define AUDIO_SR            8000u    /* = the classifier's 0-4 kHz band; 16 KB/s when streaming */
#define AUDIO_DMA_IRQ_PRIO  6        /* must be >= configMAX_SYSCALL_INTERRUPT_PRIORITY (5) */
#define AUDIO_ES_INPUT      0x10     /* ES8388 ADCCONTROL2: BSP value for the onboard mic */
#define AUDIO_ES_PGA        0x88     /* +24 dB PGA on both channels */
#define AUDIO_MIC_CHANNEL   2        /* 0 = left, 1 = right, 2 = auto-select at boot */
#define AUDIO_DIGITAL_GAIN  4        /* +12 dB after the PGA (saturating); measured: speaker at 30 cm only reached -45 dBFS */
#define AUDIO_SEND_RMS      0.003f   /* ~ -50 dBFS after gain (= -62 dBFS at the ADC): quieter windows are never sent */
/* Adaptive gate (privacy, C8): send only windows >= room floor + margin. Floor = quietest window of the last
 * AUDIO_FLOOR_WINDOWS s. The gate is clamped to [-50, -30] dBFS, so a loud sound (>= -30 dBFS) is always sent. */
#define AUDIO_FLOOR_WINDOWS 60
#define AUDIO_FLOOR_MARGIN_DB 6.0f
#define AUDIO_GATE_MAX_DBFS (-30.0f)
#define AUDIO_HOLD_WINDOWS  3        /* keep sending this many windows after a loud one */
#define AUDIO_LOUD_RMS      0.0316f  /* -30 dBFS: offline "loud sound (unclassified)" indication (ML-9) */
#define AUDIO_LOUD_REPEAT_MS 15000u /* at most one LOUD_SOUND event per 15 s */
#define LOUD_DISPLAY_MS     15000u

/* ---- Display ---- */
#define TZ_OFFSET_S       (8 * 3600)   /* Asia/Manila, UTC+8 */

#endif /* APP_CONFIG_H */
