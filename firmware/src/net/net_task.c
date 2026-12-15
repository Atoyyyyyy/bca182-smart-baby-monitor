/*
 * net_task.c — NetTask: RW007 Wi-Fi + lwIP (NO_SYS) + MQTT client + SNTP.
 * Single owner of lwIP. Other tasks use net_publish() (FreeRTOS queue) and net_get_status().
 */
#include "net.h"
#include "rw007.h"
#include "log.h"
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"

#include "lwip/init.h"
#include "lwip/timeouts.h"
#include "lwip/netif.h"
#include "lwip/dhcp.h"
#include "lwip/etharp.h"
#include "lwip/pbuf.h"
#include "lwip/ip_addr.h"
#include "netif/ethernet.h"
#include "lwip/apps/mqtt.h"
#include "lwip/apps/sntp.h"

/* secrets.h after lwIP: our MQTT_PORT (broker port) replaces lwIP's default macro */
#undef MQTT_PORT
#include "secrets.h"
#include "app_config.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define TOPIC_BASE      "babymon/" MQTT_DEVICE_ID "/"
#define PUB_MAX_PAYLOAD 1100
#define PUB_POOL        6

typedef struct {
    char topic[40];
    uint16_t len;
    uint8_t qos;
    uint8_t retain;
    uint8_t payload[PUB_MAX_PAYLOAD];
} pub_msg_t;

static pub_msg_t s_pub_pool[PUB_POOL];
static QueueHandle_t s_pub_free, s_pub_q;

static struct netif s_netif;
static mqtt_client_t *s_mqtt;
static net_status_t s_st;
static net_cmd_cb_t s_cmd_cb;
static volatile bool s_link_up, s_link_lost, s_scan_done, s_target_found;
static volatile bool s_mqtt_connected, s_mqtt_connecting;
static rw007_wlan_info_t s_target;
static uint64_t s_epoch_base_ms;   /* epoch ms at tick 0 */
static uint32_t s_backoff_ms = 2000;

u32_t sys_now(void) { return (u32_t)xTaskGetTickCount(); }

void lwip_port_diag(const char *fmt, ...)
{
    char b[128];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    LOGI("lwip", "%s", b);
}

void lwip_port_assert(const char *msg, const char *file, int line)
{
    log_panic("lwIP assert:");
    log_panic(msg);
    log_panic(file);
    (void)line;
    taskDISABLE_INTERRUPTS();
    for (;;) { }
}

const char *net_state_name(net_state_t s)
{
    static const char *n[] = {"INIT", "JOINING", "DHCP", "MQTT", "ONLINE", "FAULT"};
    return (s <= NET_ST_FAULT) ? n[s] : "?";
}

const net_status_t *net_get_status(void) { return &s_st; }
void net_set_cmd_callback(net_cmd_cb_t cb) { s_cmd_cb = cb; }

uint64_t net_time_ms(void)
{
    if (!s_st.time_valid) return 0;
    return s_epoch_base_ms + (uint64_t)xTaskGetTickCount();
}

void net_sntp_set_time(unsigned long sec, unsigned long us)
{
    uint64_t now = (uint64_t)sec * 1000ULL + us / 1000UL;
    s_epoch_base_ms = now - (uint64_t)xTaskGetTickCount();
    if (!s_st.time_valid) LOGI("net", "SNTP time set: epoch=%lu", sec);
    s_st.time_valid = true;
}

bool net_publish(const char *topic_suffix, const void *payload, uint16_t len, uint8_t qos, bool retain)
{
    pub_msg_t *m;
    if (len > PUB_MAX_PAYLOAD || !s_pub_free) return false;
    if (xQueueReceive(s_pub_free, &m, 0) != pdPASS) return false;
    snprintf(m->topic, sizeof m->topic, "%s%s", TOPIC_BASE, topic_suffix);
    memcpy(m->payload, payload, len);
    m->len = len;
    m->qos = qos;
    m->retain = retain ? 1 : 0;
    if (xQueueSend(s_pub_q, &m, 0) != pdPASS) {
        xQueueSend(s_pub_free, &m, 0);
        return false;
    }
    return true;
}

/* ---------------- RW007 callbacks (NetTask context) ---------------- */

static void on_eth(const uint8_t *frame, uint16_t len)
{
    struct pbuf *p = pbuf_alloc(PBUF_RAW, len, PBUF_POOL);
    if (!p) return;
    pbuf_take(p, frame, len);
    if (s_netif.input(p, &s_netif) != ERR_OK) pbuf_free(p);
}

static void on_event(uint32_t evt, const void *data, uint32_t len)
{
    switch (evt) {
    case RW007_EVT_SCAN_REPORT: {
        if (len < sizeof(rw007_wlan_info_t)) break;
        const rw007_wlan_info_t *i = (const rw007_wlan_info_t *)data;
        char ssid[33] = {0};
        memcpy(ssid, i->ssid, i->ssid_len > 32 ? 32 : i->ssid_len);
        LOGI("wifi", "scan: %-24s ch=%2d rssi=%4d sec=0x%08lx", ssid, i->channel, i->rssi,
             (unsigned long)i->security);
        if (strcmp(ssid, WIFI_SSID) == 0 && (!s_target_found || i->rssi > s_target.rssi)) {
            memcpy(&s_target, i, sizeof s_target);
            s_target_found = true;
        }
        break;
    }
    case RW007_EVT_SCAN_DONE:   s_scan_done = true; break;
    case RW007_EVT_CONNECT:     s_link_up = true; LOGI("wifi", "event: CONNECT"); break;
    case RW007_EVT_CONNECT_FAIL:
    case RW007_EVT_DISCONNECT:
        LOGI("wifi", "event: %s", evt == RW007_EVT_DISCONNECT ? "DISCONNECT" : "CONNECT_FAIL");
        s_link_up = false;
        s_link_lost = true;
        break;
    default: break;
    }
}

/* ---------------- lwIP netif ---------------- */

static err_t netif_linkoutput(struct netif *n, struct pbuf *p)
{
    if (p->tot_len > RW007_MAX_DATA_LEN) return ERR_BUF;
    uint8_t *b = rw007_tx_alloc(20);
    if (!b) return ERR_MEM;
    pbuf_copy_partial(p, b, p->tot_len, 0);
    rw007_tx_submit(b, p->tot_len);
    return ERR_OK;
}

static uint8_t s_mac[6];

static err_t netif_init_rw007(struct netif *n)
{
    n->name[0] = 'w';
    n->name[1] = '0';
    n->output = etharp_output;
    n->linkoutput = netif_linkoutput;
    n->mtu = 1500;
    n->hwaddr_len = 6;
    memcpy(n->hwaddr, s_mac, 6);
    n->flags = NETIF_FLAG_BROADCAST | NETIF_FLAG_ETHARP | NETIF_FLAG_ETHERNET;
#if LWIP_NETIF_HOSTNAME
    n->hostname = "babymon-" MQTT_DEVICE_ID;
#endif
    return ERR_OK;
}

/* ---------------- MQTT ---------------- */

static char s_in_topic[64];

static void mqtt_in_pub(void *arg, const char *topic, u32_t tot_len)
{
    strncpy(s_in_topic, topic, sizeof s_in_topic - 1);
}

static void mqtt_in_data(void *arg, const u8_t *data, u16_t len, u8_t flags)
{
    static char buf[512];
    static uint16_t used;
    if (used + len < sizeof buf) {
        memcpy(buf + used, data, len);
        used += len;
    }
    if (flags & MQTT_DATA_FLAG_LAST) {
        buf[used] = 0;
        if (s_cmd_cb && strstr(s_in_topic, "/cmd")) s_cmd_cb(buf, used);
        used = 0;
    }
}

static void mqtt_conn_cb(mqtt_client_t *c, void *arg, mqtt_connection_status_t status)
{
    s_mqtt_connecting = false;
    if (status == MQTT_CONNECT_ACCEPTED) {
        s_mqtt_connected = true;
        s_backoff_ms = 2000;
        LOGI("mqtt", "connected to %s:%d", MQTT_HOST_IP, MQTT_BROKER_PORT);
        mqtt_publish(c, TOPIC_BASE "status", "online", 6, 1, 1, NULL, NULL);
        mqtt_set_inpub_callback(c, mqtt_in_pub, mqtt_in_data, NULL);
        mqtt_subscribe(c, TOPIC_BASE "cmd", 1, NULL, NULL);
    } else {
        if (s_mqtt_connected) s_st.reconnects++;
        s_mqtt_connected = false;
        LOGI("mqtt", "connection lost/refused (status=%d)", (int)status);
    }
}

static void mqtt_start(void)
{
    static struct mqtt_connect_client_info_t ci;
    ip_addr_t ip;
    memset(&ci, 0, sizeof ci);
    ci.client_id = MQTT_DEVICE_ID;
    ci.client_user = MQTT_USERNAME;
    ci.client_pass = MQTT_PASSWORD;
    ci.keep_alive = 30;
    ci.will_topic = TOPIC_BASE "status";
    ci.will_msg = "offline";
    ci.will_qos = 1;
    ci.will_retain = 1;
    ipaddr_aton(MQTT_HOST_IP, &ip);
    if (!s_mqtt) s_mqtt = mqtt_client_new();
    if (!s_mqtt) return;
    err_t e = mqtt_client_connect(s_mqtt, &ip, MQTT_BROKER_PORT, mqtt_conn_cb, NULL, &ci);
    s_mqtt_connecting = (e == ERR_OK);
    if (e != ERR_OK) LOGI("mqtt", "connect() err=%d", (int)e);
}

static void pub_done(void *arg, err_t result)
{
    if (result == ERR_OK) {
        s_st.publishes++;
        s_st.last_ok_ms = xTaskGetTickCount();
    } else {
        s_st.publish_fail++;
    }
}

static void drain_publish_queue(void)
{
    pub_msg_t *m;
    while (s_mqtt_connected && xQueuePeek(s_pub_q, &m, 0) == pdPASS) {
        err_t e = mqtt_publish(s_mqtt, m->topic, m->payload, m->len, m->qos, m->retain, pub_done, NULL);
        if (e == ERR_MEM) return;            /* ring buffer full: retry next loop */
        xQueueReceive(s_pub_q, &m, 0);
        if (e != ERR_OK) s_st.publish_fail++;
        xQueueSend(s_pub_free, &m, 0);
    }
}

/* ---------------- Wi-Fi bring-up ---------------- */

static int wifi_bringup(void)
{
    char buf[64];
    uint32_t n;
    if (rw007_init(on_eth, on_event) != 0) return -1;
    int r = rw007_cmd(RW007_CMD_INIT, NULL, 0, NULL, NULL, 5000);
    LOGI("wifi", "CMD_INIT -> %d", r);
    if (r == -100) return -2;
    uint32_t mode = RW007_MODE_STATION;
    r = rw007_cmd(RW007_CMD_SET_MODE, &mode, sizeof mode, NULL, NULL, 5000);
    LOGI("wifi", "SET_MODE(STA) -> %d", r);
    n = sizeof buf - 1; memset(buf, 0, sizeof buf);
    if (rw007_cmd(RW007_CMD_GET_SN, NULL, 0, buf, &n, 3000) == 0) LOGI("wifi", "rw007 sn: %s", buf);
    n = sizeof buf - 1; memset(buf, 0, sizeof buf);
    if (rw007_cmd(RW007_CMD_GET_VSR, NULL, 0, buf, &n, 3000) == 0) LOGI("wifi", "rw007 fw: %s", buf);
    n = 8; memset(buf, 0, sizeof buf);
    if (rw007_cmd(RW007_CMD_MAC_GET, NULL, 0, buf, &n, 3000) == 0) {
        memcpy(s_mac, buf, 6);
        LOGI("wifi", "mac %02x:%02x:%02x:%02x:%02x:%02x", s_mac[0], s_mac[1], s_mac[2], s_mac[3], s_mac[4], s_mac[5]);
    }
    return 0;
}

static int wifi_join(void)
{
    rw007_ap_info_t ap;
    s_scan_done = false;
    s_target_found = false;
    int r = rw007_cmd(RW007_CMD_SCAN, NULL, 0, NULL, NULL, 8000);
    TickType_t t0 = xTaskGetTickCount();
    while (!s_scan_done && (xTaskGetTickCount() - t0) < pdMS_TO_TICKS(8000)) rw007_poll(pdMS_TO_TICKS(20));
    LOGI("wifi", "scan r=%d done=%d target %s", r, (int)s_scan_done, s_target_found ? "FOUND" : "not seen");

    memset(&ap, 0, sizeof ap);
    if (s_target_found) {
        memcpy(&ap.info, &s_target, sizeof ap.info);
    } else {
        ap.info.security = RW007_SEC_WPA2_AES_PSK;
        ap.info.channel = -1;
    }
    ap.info.band = 1;
    ap.info.datarate = 0;
    ap.info.rssi = 0;
    ap.info.hidden = 0;
    ap.info.ssid_len = (uint8_t)strlen(WIFI_SSID);
    memset(ap.info.ssid, 0, sizeof ap.info.ssid);
    memcpy(ap.info.ssid, WIFI_SSID, ap.info.ssid_len);
    strncpy(ap.passwd, WIFI_PASSWORD, sizeof ap.passwd - 1);

    s_link_lost = false;
    s_link_up = false;
    r = rw007_cmd(RW007_CMD_JOIN, &ap, sizeof ap, NULL, NULL, 20000);
    LOGI("wifi", "JOIN '%s' accepted=%d, waiting for association...", WIFI_SSID, r);
    if (r == 0) {
        /* JOIN is asynchronous: success is the CONNECT event, failure CONNECT_FAIL/DISCONNECT. */
        t0 = xTaskGetTickCount();
        while (!s_link_up && !s_link_lost && (xTaskGetTickCount() - t0) < pdMS_TO_TICKS(15000)) {
            rw007_poll(pdMS_TO_TICKS(20));
        }
        if (!s_link_up) {
            LOGI("wifi", "association failed (%s) - check WIFI_PASSWORD in secrets.h",
                 s_link_lost ? "CONNECT_FAIL" : "timeout");
            s_link_lost = false;
            return -1;
        }
        LOGI("wifi", "associated with '%s' in %lu ms", WIFI_SSID, (unsigned long)(xTaskGetTickCount() - t0));
        int32_t rssi = 0;
        uint32_t n = sizeof rssi;
        if (rw007_cmd(RW007_CMD_GET_RSSI, NULL, 0, &rssi, &n, 2000) == 0) s_st.rssi = rssi;
    }
    return r;
}

/* ---------------- task ---------------- */

static void publish_heartbeat(void)
{
    char js[160];
    const rw007_stats_t *ws = rw007_get_stats();
    int n = snprintf(js, sizeof js,
                     "{\"uptime_s\":%lu,\"heap_free\":%u,\"rssi\":%ld,\"xfers\":%lu,\"spi_err\":%lu,\"reconnects\":%lu}",
                     (unsigned long)(xTaskGetTickCount() / 1000), (unsigned)xPortGetFreeHeapSize(),
                     (long)s_st.rssi, (unsigned long)ws->xfers, (unsigned long)ws->errors,
                     (unsigned long)s_st.reconnects);
    if (n > 0) net_publish("heartbeat", js, (uint16_t)n, 0, false);
}

static void set_state(net_state_t s)
{
    if (s_st.state != s) LOGI("net", "state %s -> %s", net_state_name(s_st.state), net_state_name(s));
    s_st.state = s;
}

static void net_task(void *arg)
{
    TickType_t state_t0 = xTaskGetTickCount(), last_hb = 0, last_rssi = 0;

    set_state(NET_ST_INIT);
    while (wifi_bringup() != 0) {
        set_state(NET_ST_FAULT);
        LOGI("wifi", "RW007 bring-up failed, retrying in 5 s");
        vTaskDelay(pdMS_TO_TICKS(5000));
    }

    lwip_init();
    netif_add(&s_netif, IP4_ADDR_ANY4, IP4_ADDR_ANY4, IP4_ADDR_ANY4, NULL, netif_init_rw007, ethernet_input);
    netif_set_default(&s_netif);
    netif_set_up(&s_netif);

    ip_addr_t ntp1, ntp2;
    IP4_ADDR(ip_2_ip4(&ntp1), 216, 239, 35, 0);    /* time.google.com (anycast) */
    IP4_ADDR(ip_2_ip4(&ntp2), 162, 159, 200, 1);   /* time.cloudflare.com */

    set_state(NET_ST_JOINING);
    for (;;) {
        rw007_poll(pdMS_TO_TICKS(5));
        sys_check_timeouts();
        TickType_t now = xTaskGetTickCount();

        if (s_link_lost && s_st.state != NET_ST_JOINING) {
            s_link_lost = false;
            s_st.reconnects++;
            netif_set_link_down(&s_netif);
            dhcp_stop(&s_netif);
            sntp_stop();
            if (s_mqtt && mqtt_client_is_connected(s_mqtt)) mqtt_disconnect(s_mqtt);
            s_mqtt_connected = s_mqtt_connecting = false;
            set_state(NET_ST_JOINING);
            state_t0 = now - pdMS_TO_TICKS(s_backoff_ms);
        }

        switch (s_st.state) {
        case NET_ST_JOINING:
            if ((now - state_t0) >= pdMS_TO_TICKS(s_backoff_ms)) {
                if (wifi_join() == 0) {
                    netif_set_link_up(&s_netif);
                    dhcp_start(&s_netif);
                    set_state(NET_ST_DHCP);
                } else {
                    s_backoff_ms = (s_backoff_ms < 30000) ? s_backoff_ms * 2 : 30000;
                    LOGI("wifi", "join failed, next attempt in %lu ms", (unsigned long)s_backoff_ms);
                }
                state_t0 = xTaskGetTickCount();
            }
            break;
        case NET_ST_DHCP:
            if (dhcp_supplied_address(&s_netif)) {
                s_st.ip = ip4_addr_get_u32(netif_ip4_addr(&s_netif));
                char ipb[16], gwb[16];
                ip4addr_ntoa_r(netif_ip4_addr(&s_netif), ipb, sizeof ipb);
                ip4addr_ntoa_r(netif_ip4_gw(&s_netif), gwb, sizeof gwb);
                LOGI("net", "DHCP ip=%s gw=%s", ipb, gwb);
                sntp_setoperatingmode(SNTP_OPMODE_POLL);
                sntp_setserver(0, &ntp1);
                sntp_setserver(1, &ntp2);
                sntp_init();
                set_state(NET_ST_MQTT);
                state_t0 = now;
            } else if ((now - state_t0) > pdMS_TO_TICKS(20000)) {
                LOGI("net", "DHCP timeout, re-joining");
                s_link_lost = true;
            }
            break;
        case NET_ST_MQTT:
            if (s_mqtt_connected) {
                set_state(NET_ST_ONLINE);
            } else if (!s_mqtt_connecting && (now - state_t0) >= pdMS_TO_TICKS(s_backoff_ms)) {
                mqtt_start();
                state_t0 = now;
                s_backoff_ms = (s_backoff_ms < 30000) ? s_backoff_ms * 2 : 30000;
            }
            break;
        case NET_ST_ONLINE:
            if (!s_mqtt_connected) {
                set_state(NET_ST_MQTT);
                state_t0 = now;
                break;
            }
            drain_publish_queue();
            if ((now - last_hb) >= pdMS_TO_TICKS(5000)) {
                last_hb = now;
                publish_heartbeat();
            }
            if ((now - last_rssi) >= pdMS_TO_TICKS(30000)) {
                last_rssi = now;
                int32_t rssi = 0;
                uint32_t n = sizeof rssi;
                if (rw007_cmd(RW007_CMD_GET_RSSI, NULL, 0, &rssi, &n, 1000) == 0) s_st.rssi = rssi;
            }
            break;
        default:
            break;
        }
    }
}

void net_start(void)
{
    s_pub_free = xQueueCreate(PUB_POOL, sizeof(pub_msg_t *));
    s_pub_q = xQueueCreate(PUB_POOL, sizeof(pub_msg_t *));
    for (int i = 0; i < PUB_POOL; i++) {
        pub_msg_t *m = &s_pub_pool[i];
        xQueueSend(s_pub_free, &m, 0);
    }
    xTaskCreate(net_task, "net", 1024, NULL, 3, NULL);
}
