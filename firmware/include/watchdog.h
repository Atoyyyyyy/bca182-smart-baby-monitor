/*
 * watchdog.h - IWDG with per-task check-ins (FW-12).
 *
 * Every monitored task calls wd_checkin() once per loop. HealthTask calls wd_service() every second and
 * refreshes the IWDG (timeout ~8.2 s) only if every task that has checked in at least once did so within its
 * limit. A hung or starved task therefore resets the board within ~10 s, and the boot event reports
 * "reset cause: watchdog (IWDG)". A task that stops on purpose (e.g. audio disabled after a codec fault)
 * calls wd_release() first.
 */
#ifndef WATCHDOG_H
#define WATCHDOG_H

#include <stdint.h>

typedef enum { WD_SENSOR = 0, WD_EVENT, WD_UI, WD_NET, WD_AUDIO, WD_COUNT } wd_id_t;

void wd_start(void);                 /* starts the IWDG (call from HealthTask, scheduler running) */
void wd_checkin(wd_id_t id);
void wd_release(wd_id_t id);
int  wd_service(void);               /* 0 = refreshed, -1 = a task is late (not refreshed) */
uint32_t wd_worst_gap_ms(wd_id_t id);/* longest gap between two check-ins seen so far */
const char *wd_name(wd_id_t id);

#endif /* WATCHDOG_H */
