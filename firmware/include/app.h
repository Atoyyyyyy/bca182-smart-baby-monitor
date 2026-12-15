/*
 * app.h - application layer: shared state + message types for SensorTask, EventMgrTask, UiTask.
 *
 *  SensorTask --MSG_SAMPLE (1 Hz)--> g_app_q --> EventMgrTask --> net_publish (events/telemetry)
 *  NetTask cmd callback --MSG_CRY / MSG_REMOTE_ACK--^         \--> state (mutex) --> UiTask (LCD/LED/buzzer)
 *  UiTask keys --MSG_KEY--^
 */
#ifndef APP_H
#define APP_H

#include <stdbool.h>
#include <stdint.h>
#include "FreeRTOS.h"
#include "queue.h"
#include "event_logic.h"

enum { MSG_SAMPLE = 1, MSG_CRY, MSG_REMOTE_ACK, MSG_KEY, MSG_LOUD, MSG_WD_TEST };
enum { KEY_NONE = 0, KEY_ACK, KEY_MUTE, KEY_TEST };

typedef struct {
    float t_c, rh, lux, tilt_deg;
    float ax, ay, az, gyro_max_dps;
    uint16_t prox, ir;
    uint8_t valid;          /* EL_VALID_* */
    uint8_t moved;          /* motion seen during the last second */
} sensor_data_t;

typedef struct {
    uint8_t type;
    union {
        sensor_data_t s;
        struct { uint8_t state; float prob; uint32_t event_id; } cry;
        struct { uint32_t event_id; } ack;
        uint8_t key;
        struct { int16_t dbfs; } loud;
    } u;
} app_msg_t;

typedef struct {
    sensor_data_t s;
    bool have_sample;
    uint32_t sample_tick;
    uint32_t active_mask;           /* el_active_mask() */
    uint8_t cry_state;              /* 0 quiet/unknown, 1 crying, 2 acknowledged */
    float cry_prob;
    uint32_t cry_event_id;
    uint32_t cry_tick;
    bool ringing;
    uint8_t alarm_src;
    bool muted;
    uint32_t mute_left_ms;
    uint32_t ev_queued, ev_sent, ev_dropped, ev_pending;
    uint32_t sensor_err;
    uint32_t sensor_period_us, sensor_jitter_us_max;
    uint32_t q_drops;
    uint8_t self_test;              /* >0 while a self-test pattern runs */
    uint32_t loud_tick;             /* last offline loud sound (ML-9), 0 = none */
    int16_t loud_dbfs;
    int lcd_id;
} app_state_t;

typedef struct {
    volatile uint32_t windows, windows_sent, windows_quiet, windows_dropped, overruns, dma_timeouts;
    volatile uint32_t isr_latency_us_max, last_tx_ms, clipped;
    volatile float level_dbfs;
    volatile float floor_dbfs, gate_dbfs;   /* adaptive send gate */
    volatile int16_t peak;
    volatile uint8_t channel, fault;
} audio_stats_t;
extern audio_stats_t g_audio;
void audio_task_start(void);

extern QueueHandle_t g_app_q;

void app_start(void);                       /* creates queue, mutex and the three app tasks */
void app_get(app_state_t *out);             /* consistent snapshot (mutex) */
void app_lock(void);
void app_unlock(void);
app_state_t *app_state_unsafe(void);        /* only between app_lock()/app_unlock() */
bool app_post(const app_msg_t *m);          /* non-blocking; counts drops */

void sensor_task_start(void);
void event_task_start(void);
void ui_task_start(void);
void sensor_request_rezero(void);           /* tilt reference := current orientation */

#endif /* APP_H */
