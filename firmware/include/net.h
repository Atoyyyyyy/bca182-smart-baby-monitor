#ifndef NET_H
#define NET_H

#include <stdint.h>
#include <stdbool.h>

typedef enum {
    NET_ST_INIT = 0,     /* bringing up the RW007 */
    NET_ST_JOINING,      /* associating with the AP */
    NET_ST_DHCP,         /* waiting for an IP */
    NET_ST_MQTT,         /* connecting to the broker */
    NET_ST_ONLINE,       /* broker connected */
    NET_ST_FAULT         /* module not responding: retrying */
} net_state_t;

typedef struct {
    net_state_t state;
    uint32_t ip;             /* network byte order, 0 if none */
    int32_t rssi;
    uint32_t reconnects;
    uint32_t publishes, publish_fail;
    uint32_t last_ok_ms;     /* tick of last successful publish */
    bool time_valid;
} net_status_t;

/* Create the NetTask (owns RW007 + lwIP + MQTT). */
void net_start(void);
const net_status_t *net_get_status(void);
const char *net_state_name(net_state_t s);

/* Wall clock from SNTP: Unix epoch milliseconds, or 0 if not synchronised yet. */
uint64_t net_time_ms(void);

/* Queue a publish from any task (payload copied). topic_suffix is appended to
 * "babymon/<device-id>/". Returns false if the outgoing queue is full. */
bool net_publish(const char *topic_suffix, const void *payload, uint16_t len, uint8_t qos, bool retain);

/* Callback for messages on babymon/<device-id>/cmd (runs in NetTask context: keep it short). */
typedef void (*net_cmd_cb_t)(const char *payload, uint16_t len);
void net_set_cmd_callback(net_cmd_cb_t cb);

#endif /* NET_H */
