/*
 * app_state.c - shared application state (guarded by a mutex) and the EventMgr input queue.
 */
#include "app.h"
#include "app_config.h"
#include "semphr.h"
#include <string.h>

QueueHandle_t g_app_q;
static SemaphoreHandle_t s_mx;
static app_state_t s_state;

void app_lock(void)   { xSemaphoreTake(s_mx, portMAX_DELAY); }
void app_unlock(void) { xSemaphoreGive(s_mx); }
app_state_t *app_state_unsafe(void) { return &s_state; }

void app_get(app_state_t *out)
{
    app_lock();
    memcpy(out, &s_state, sizeof *out);
    app_unlock();
}

bool app_post(const app_msg_t *m)
{
    if (xQueueSend(g_app_q, m, 0) == pdPASS) return true;
    app_lock();
    s_state.q_drops++;                 /* FW-13: queue full -> count + log, never block producers */
    app_unlock();
    return false;
}

void app_start(void)
{
    s_mx = xSemaphoreCreateMutex();
    g_app_q = xQueueCreate(APP_QUEUE_LEN, sizeof(app_msg_t));
    configASSERT(s_mx && g_app_q);
    event_task_start();
    sensor_task_start();
    ui_task_start();
    audio_task_start();
}
