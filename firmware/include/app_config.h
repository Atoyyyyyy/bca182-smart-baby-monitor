#ifndef APP_CONFIG_H
#define APP_CONFIG_H
/* All tunables in one place (FW-7). Thresholds are mirrored in docs/PRD.md section 5. */

#define FW_NAME     "babymon-rtspark"
#define FW_VERSION  "0.3.0-m4"

/* Backend broker TCP port on the laptop (host side of docker compose mapping 1884->1883) */
#define MQTT_BROKER_PORT  1884

/* ---- Task priorities (higher = more urgent; configMAX_PRIORITIES = 7, timer task = 6) ----
 *   wifi_xfer 4 (net/rw007.c) > net 3 (net/net_task.c) = eventmgr 3 > sensor 2 = ui 2 > health 1 */
#define PRIO_EVENT      3
#define PRIO_SENSOR     2
#define PRIO_UI         2
#define PRIO_HEALTH     1

/* ---- Task stack sizes (words) ---- */
#define STACK_EVENT     1024
#define STACK_SENSOR    512
#define STACK_UI        640
#define STACK_HEALTH    512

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

/* ---- Display ---- */
#define TZ_OFFSET_S       (8 * 3600)   /* Asia/Manila, UTC+8 */

#endif /* APP_CONFIG_H */
