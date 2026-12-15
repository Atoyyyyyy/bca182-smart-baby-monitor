/*
 * watchdog.c - IWDG kicked only when all monitored tasks have checked in (FW-12). See watchdog.h.
 */
#include "watchdog.h"
#include "FreeRTOS.h"
#include "task.h"
#include "log.h"
#include "stm32f4xx_hal.h"

/* Max time between check-ins. NetTask gets 30 s: wifi_join() on the RW007 blocks for several seconds. */
static const uint32_t s_limit_ms[WD_COUNT] = { 2000, 2000, 2000, 30000, 3000 };
static const char *const s_name[WD_COUNT] = { "sensor", "eventmgr", "ui", "net", "audio" };

static volatile TickType_t s_last[WD_COUNT];
static volatile uint32_t s_worst[WD_COUNT];
static volatile uint8_t s_on[WD_COUNT];
static IWDG_HandleTypeDef s_iwdg;
static uint8_t s_started, s_reported;

void wd_start(void)
{
    __HAL_DBGMCU_FREEZE_IWDG();                 /* do not reset while halted in the debugger */
    s_iwdg.Instance = IWDG;
    s_iwdg.Init.Prescaler = IWDG_PRESCALER_64;  /* LSI ~32 kHz / 64 = 500 Hz */
    s_iwdg.Init.Reload = 4095;                  /* ~8.2 s */
    if (HAL_IWDG_Init(&s_iwdg) == HAL_OK) {
        s_started = 1;
        LOGI("wdog", "IWDG started (~8.2 s); limits: sensor/eventmgr/ui 2 s, audio 3 s, net 30 s");
    } else {
        LOGI("wdog", "IWDG init FAILED");
    }
}

void wd_checkin(wd_id_t id)
{
    const TickType_t now = xTaskGetTickCount();
    if (s_on[id]) {
        const uint32_t gap = (uint32_t)(now - s_last[id]) * portTICK_PERIOD_MS;
        if (gap > s_worst[id]) s_worst[id] = gap;
    }
    s_last[id] = now;
    s_on[id] = 1;
}

void wd_release(wd_id_t id) { s_on[id] = 0; }

uint32_t wd_worst_gap_ms(wd_id_t id) { return s_worst[id]; }

const char *wd_name(wd_id_t id) { return (id < WD_COUNT) ? s_name[id] : "?"; }

int wd_service(void)
{
    const TickType_t now = xTaskGetTickCount();
    for (int i = 0; i < WD_COUNT; i++) {
        if (s_on[i] && (uint32_t)(now - s_last[i]) * portTICK_PERIOD_MS > s_limit_ms[i]) {
            if (!s_reported) {
                s_reported = 1;
                LOGI("wdog", "task '%s' missed its check-in (%lu ms > %lu ms): IWDG not refreshed, reset follows",
                     s_name[i], (unsigned long)((now - s_last[i]) * portTICK_PERIOD_MS), (unsigned long)s_limit_ms[i]);
            }
            return -1;
        }
    }
    if (s_started) HAL_IWDG_Refresh(&s_iwdg);
    return 0;
}
