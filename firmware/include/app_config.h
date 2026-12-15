#ifndef APP_CONFIG_H
#define APP_CONFIG_H

#define FW_NAME     "babymon-rtspark"
#define FW_VERSION  "0.1.0-m0"

/* Task priorities (higher number = higher priority; configMAX_PRIORITIES = 7) */
#define PRIO_BLINK      1
#define PRIO_HEALTH     1

/* Task stack sizes (words) */
#define STACK_BLINK     160
#define STACK_HEALTH    320

/* Periods (ms) */
#define BLINK_PERIOD_MS   500
#define HEALTH_PERIOD_MS  2000

#endif /* APP_CONFIG_H */
