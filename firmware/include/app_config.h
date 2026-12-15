#ifndef APP_CONFIG_H
#define APP_CONFIG_H

#define FW_NAME     "babymon-rtspark"
#define FW_VERSION  "0.2.0-m1"

/* Backend broker TCP port on the laptop (host side of docker compose mapping 1884->1883) */
#define MQTT_BROKER_PORT  1884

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
