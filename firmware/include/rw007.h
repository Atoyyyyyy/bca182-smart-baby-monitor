/*
 * rw007.h — RW007 Wi-Fi module host driver (SPI2) for STM32Cube HAL + FreeRTOS.
 *
 * Protocol (frame layout, magic words, two-stage master/slave handshake, command IDs)
 * ported from the RT-Thread "rw007" package, Apache-2.0:
 *   https://github.com/RT-Thread-packages/rw007  (src/spi_wifi_rw007.c, inc/spi_wifi_rw007.h)
 * Re-implemented without any RT-Thread APIs: HAL SPI/GPIO/EXTI + FreeRTOS event group,
 * queues and a mutex.
 */
#ifndef RW007_H
#define RW007_H

#include <stdint.h>
#include "FreeRTOS.h"

#define RW007_MAX_DATA_LEN      1520

/* Command IDs (RW00x_CMD in the original driver) */
enum {
    RW007_CMD_INIT = 0, RW007_CMD_SET_MODE, RW007_CMD_MAC_GET, RW007_CMD_MAC_SET,
    RW007_CMD_GET_SN, RW007_CMD_GET_VSR, RW007_CMD_SCAN, RW007_CMD_JOIN,
    RW007_CMD_SOFTAP, RW007_CMD_DISCONNECT, RW007_CMD_AP_STOP, RW007_CMD_AP_DEAUTH,
    RW007_CMD_SCAN_STOP, RW007_CMD_GET_RSSI, RW007_CMD_MAX = 26
};

/* Asynchronous events (rt_wlan_dev_event_t) */
enum {
    RW007_EVT_INIT_DONE = 0, RW007_EVT_CONNECT, RW007_EVT_CONNECT_FAIL, RW007_EVT_DISCONNECT,
    RW007_EVT_AP_START, RW007_EVT_AP_STOP, RW007_EVT_AP_ASSOCIATED, RW007_EVT_AP_DISASSOCIATED,
    RW007_EVT_AP_ASSOCIATE_FAILED, RW007_EVT_SCAN_REPORT, RW007_EVT_SCAN_DONE
};

#define RW007_MODE_STATION          1U
#define RW007_SEC_OPEN              0x00000000UL
#define RW007_SEC_WPA2_AES_PSK      0x00400004UL
#define RW007_SEC_WPA2_MIXED_PSK    0x00400006UL

/* Binary-compatible with RT-Thread struct rt_wlan_info (60 bytes, little-endian). */
typedef struct {
    uint32_t security;
    uint32_t band;          /* 1 = 2.4 GHz */
    uint32_t datarate;
    int16_t  channel;
    int16_t  rssi;
    uint8_t  ssid_len;
    uint8_t  ssid[33];
    uint8_t  bssid[6];
    uint8_t  hidden;
    uint8_t  _pad[3];
} rw007_wlan_info_t;

/* Binary-compatible with struct rw007_ap_info_value (info + 32-byte passphrase). */
typedef struct {
    rw007_wlan_info_t info;
    char passwd[32];
} rw007_ap_info_t;

typedef struct {
    uint32_t xfers, retries, errors, timeouts, rx_frames, tx_frames, rx_drops;
} rw007_stats_t;

/* Callbacks run in the caller of rw007_poll() (NetTask), never in the SPI task. */
typedef void (*rw007_eth_rx_cb_t)(const uint8_t *frame, uint16_t len);
typedef void (*rw007_event_cb_t)(uint32_t evt, const void *data, uint32_t len);

/* Reset module, start the SPI transfer task. Returns 0 on success. */
int rw007_init(rw007_eth_rx_cb_t eth_cb, rw007_event_cb_t evt_cb);

/* Send a command and wait for its response (keeps servicing rx while waiting).
 * Returns the module's result code (0 = OK) or -100 on timeout. */
int rw007_cmd(uint32_t cmd, const void *param, uint32_t param_len,
              void *out, uint32_t *out_len, uint32_t timeout_ms);

/* Queue one Ethernet frame for transmission. Returns 0 or -1 if no buffer within wait_ms. */
int rw007_send_eth(const void *frame, uint16_t len, uint32_t wait_ms);
/* Same, but gathers the frame from an lwIP pbuf chain via a copy function. */
uint8_t *rw007_tx_alloc(uint32_t wait_ms);
void rw007_tx_submit(uint8_t *buf, uint16_t len);

/* Process received frames/events (calls the callbacks). Blocks up to wait_ticks for the first item. */
void rw007_poll(TickType_t wait_ticks);

const rw007_stats_t *rw007_get_stats(void);

/* Exported for the EXTI dispatcher in stm32f4xx_it.c */
void rw007_int_isr(void);

#endif /* RW007_H */
