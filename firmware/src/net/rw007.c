/*
 * rw007.c — RW007 SPI Wi-Fi host driver for STM32Cube HAL + FreeRTOS.
 *
 * Ported from RT-Thread-packages/rw007 (Apache-2.0, (c) RT-Thread Development Team):
 * the SPI framing (master request / slave response headers, magic words, data packet
 * layout, command and event IDs) and the two-stage transfer algorithm of
 * wifi_data_transfer()/spi_wifi_data_thread_entry() are kept; every RT-Thread API was
 * replaced: rt_spi -> SPI2 register transfers (HAL init), rt_pin -> HAL GPIO/EXTI,
 * rt_event -> FreeRTOS event group, rt_mempool/rt_mailbox -> FreeRTOS queues.
 */
#include "rw007.h"
#include "board_pins.h"
#include "log.h"
#include "task.h"
#include "queue.h"
#include "semphr.h"
#include "event_groups.h"
#include <string.h>

/* ---- wire format (little-endian) ---- */
#define MASTER_MAGIC1   0x67452301UL
#define MASTER_MAGIC2   0xEFCDAB89UL
#define SLAVE_MAGIC1    0x98BADCFEUL
#define SLAVE_MAGIC2    0x10325476UL
#define MASTER_FLAG_MRDY 0x01
#define SLAVE_FLAG_SRDY  0x01

enum { PH_MASTER_CMD = 1, PH_MASTER_DATA, PH_SLAVE_CMD, PH_SLAVE_DATA };
enum { XFER_OK = 0, XFER_ERR, XFER_CONTINUE };
enum { DT_STA_ETH = 1, DT_AP_ETH, DT_PROMISC, DT_CMD, DT_RESP, DT_CB, DT_BLE };

typedef struct __attribute__((packed)) {
    uint8_t  reserve1;
    uint8_t  flag_type;     /* bits 0..3 flag, bits 4..7 type */
    uint16_t reserve2;
    uint16_t seq;
    uint16_t m2s_len;
    uint32_t magic1;
    uint32_t magic2;
} master_req_t;

typedef struct __attribute__((packed)) {
    uint8_t  reserve1;
    uint8_t  flag_type;     /* bits 0..3 flag, bits 4..7 type */
    uint8_t  bufs;          /* bits 0..3 slave_rx_buf, bits 4..7 slave_tx_buf */
    uint8_t  reserve2;
    uint16_t seq;
    uint16_t s2m_len;
    uint32_t magic1;
    uint32_t magic2;
} slave_resp_t;

typedef struct {
    uint32_t data_len;
    uint32_t data_type;
    uint8_t  buffer[RW007_MAX_DATA_LEN];
} pkt_t;

#define PKT_HDR         8U
#define MAX_PKT_SIZE    (PKT_HDR + RW007_MAX_DATA_LEN)

typedef struct __attribute__((packed)) {
    uint32_t cmd;
    uint32_t len;
    int32_t  result;
    uint8_t  value[];
} resp_hdr_t;

_Static_assert(sizeof(master_req_t) == 16, "master header size");
_Static_assert(sizeof(slave_resp_t) == 16, "slave header size");
_Static_assert(sizeof(rw007_wlan_info_t) == 60, "rt_wlan_info layout");
_Static_assert(sizeof(rw007_ap_info_t) == 92, "ap_info_value layout");

/* ---- buffers (static, DMA-capable SRAM) ---- */
#define TX_POOL 4
#define RX_POOL 6
static pkt_t s_tx_pkts[TX_POOL] __attribute__((aligned(4)));
static pkt_t s_rx_pkts[RX_POOL] __attribute__((aligned(4)));
static pkt_t s_resp_pkt __attribute__((aligned(4)));

static QueueHandle_t s_tx_free, s_tx_pending, s_rx_free, s_rx_ready;
static EventGroupHandle_t s_evt;
static SemaphoreHandle_t s_cmd_mutex, s_resp_sem;
static volatile uint32_t s_wait_cmd = 0xFFFFFFFFUL;
static rw007_eth_rx_cb_t s_eth_cb;
static rw007_event_cb_t s_evt_cb;
static rw007_stats_t s_stats;
static SPI_HandleTypeDef s_hspi;

#define EVT_SLAVE_INT   (1U << 0)
#define EVT_MASTER_DATA (1U << 1)
#define SLAVE_INT_TIMEOUT_MS 100

/* ---- low level ---- */
static inline void cs_low(void)  { HAL_GPIO_WritePin(WIFI_CS_PORT, WIFI_CS_PIN, GPIO_PIN_RESET); }
static inline void cs_high(void) { HAL_GPIO_WritePin(WIFI_CS_PORT, WIFI_CS_PIN, GPIO_PIN_SET); }

static void spi_xfer(const uint8_t *tx, uint8_t *rx, uint32_t len)
{
    SPI_TypeDef *spi = s_hspi.Instance;
    for (uint32_t i = 0; i < len; i++) {
        while (!(spi->SR & SPI_SR_TXE)) { }
        *(volatile uint8_t *)&spi->DR = tx ? tx[i] : 0x00;
        while (!(spi->SR & SPI_SR_RXNE)) { }
        uint8_t b = *(volatile uint8_t *)&spi->DR;
        if (rx) rx[i] = b;
    }
    while (spi->SR & SPI_SR_BSY) { }
}

static int wait_slave_int(uint32_t ms)
{
    EventBits_t b = xEventGroupWaitBits(s_evt, EVT_SLAVE_INT, pdTRUE, pdTRUE, pdMS_TO_TICKS(ms));
    return (b & EVT_SLAVE_INT) ? 0 : -1;
}

void rw007_int_isr(void)
{
    BaseType_t woken = pdFALSE;
    if (s_evt && xEventGroupSetBitsFromISR(s_evt, EVT_SLAVE_INT, &woken) == pdPASS) {
        portYIELD_FROM_ISR(woken);
    }
}

/* One master/slave exchange; mirrors wifi_data_transfer() of the original driver. */
static int data_transfer(uint16_t seq, pkt_t **rx_io, const pkt_t *tx)
{
    master_req_t cmd;
    slave_resp_t resp;
    uint32_t max_len = 0;
    pkt_t *rx = *rx_io;

    memset(&cmd, 0, sizeof cmd);
    cmd.seq = seq;
    cmd.magic1 = MASTER_MAGIC1;
    cmd.magic2 = MASTER_MAGIC2;
    uint8_t flag = rx ? MASTER_FLAG_MRDY : 0;
    if (tx && (tx->data_len == 0 || tx->data_len > RW007_MAX_DATA_LEN)) tx = NULL;
    if (tx) cmd.m2s_len = (uint16_t)(tx->data_len + PKT_HDR);

    /* Stage 1: command phase */
    cmd.flag_type = (uint8_t)((PH_MASTER_CMD << 4) | flag);
    memset(&resp, 0, sizeof resp);
    cs_low();
    spi_xfer((const uint8_t *)&cmd, (uint8_t *)&resp, sizeof resp);
    xEventGroupClearBits(s_evt, EVT_SLAVE_INT);
    cs_high();

    if (resp.magic1 != SLAVE_MAGIC1 || resp.magic2 != SLAVE_MAGIC2 || (resp.flag_type >> 4) != PH_SLAVE_CMD) {
        vTaskDelay(1);
        return XFER_ERR;
    }
    if (wait_slave_int(SLAVE_INT_TIMEOUT_MS) != 0) s_stats.timeouts++;

    /* Stage 2: data phase header */
    cmd.flag_type = (uint8_t)((PH_MASTER_DATA << 4) | flag);
    memset(&resp, 0, sizeof resp);
    cs_low();
    spi_xfer((const uint8_t *)&cmd, (uint8_t *)&resp, sizeof resp);
    if (resp.magic1 != SLAVE_MAGIC1 || resp.magic2 != SLAVE_MAGIC2 || resp.seq != seq ||
        (resp.flag_type >> 4) != PH_SLAVE_DATA) {
        cs_high();
        vTaskDelay(1);
        return XFER_ERR;
    }
    if ((resp.flag_type & 0x0F) & SLAVE_FLAG_SRDY) max_len = cmd.m2s_len;
    if (resp.s2m_len > MAX_PKT_SIZE) resp.s2m_len = 0;
    if (resp.s2m_len > max_len) max_len = resp.s2m_len;

    if (resp.s2m_len == 0 && rx) {      /* nothing to receive: give the buffer back */
        xQueueSend(s_rx_free, &rx, 0);
        rx = NULL;
    }
    spi_xfer((const uint8_t *)tx, (uint8_t *)rx, (max_len + 3U) & ~3U);
    cs_high();

    if (rx) {
        if (xQueueSend(s_rx_ready, &rx, 0) != pdPASS) {
            s_stats.rx_drops++;
            xQueueSend(s_rx_free, &rx, 0);
        }
        rx = NULL;
    }
    *rx_io = rx;

    if (wait_slave_int(SLAVE_INT_TIMEOUT_MS) != 0) s_stats.timeouts++;
    return ((resp.bufs >> 4) > 0) ? XFER_CONTINUE : XFER_OK;
}

static int spi_transfer(const pkt_t *tx)
{
    static uint16_t seq;
    pkt_t *rx = NULL;
    if (xQueueReceive(s_rx_free, &rx, 0) != pdPASS) rx = NULL;
    if (++seq >= 65534U) seq = 1;
    s_stats.xfers++;
    for (int retry = 0; retry < 3; retry++) {
        int r = data_transfer(seq, &rx, tx);
        if (r != XFER_ERR) {
            if (rx) xQueueSend(s_rx_free, &rx, 0);
            return r;
        }
        s_stats.retries++;
    }
    s_stats.errors++;
    if (rx) xQueueSend(s_rx_free, &rx, 0);
    return XFER_ERR;
}

/* Transfer task: mirrors spi_wifi_data_thread_entry(). */
static void wifi_xfer_task(void *arg)
{
    int empty_read = 1;
    pkt_t *tx = NULL;
    for (;;) {
        xEventGroupWaitBits(s_evt, EVT_SLAVE_INT | EVT_MASTER_DATA, pdTRUE, pdFALSE, portMAX_DELAY);
        if (!tx && xQueueReceive(s_tx_pending, &tx, 0) != pdPASS) tx = NULL;

        int state = spi_transfer(tx);
        if (state != XFER_ERR && tx) {
            xQueueSend(s_tx_free, &tx, 0);
            tx = NULL;
        }
        if (uxQueueMessagesWaiting(s_tx_pending) > 0 || tx) xEventGroupSetBits(s_evt, EVT_MASTER_DATA);

        if (state == XFER_CONTINUE) {
            xEventGroupSetBits(s_evt, EVT_SLAVE_INT);
            empty_read = 1;
        } else if (state == XFER_OK && empty_read) {
            xEventGroupSetBits(s_evt, EVT_SLAVE_INT);
            empty_read = 0;
        } else {
            empty_read = 1;
        }
    }
}

/* ---- public API ---- */

uint8_t *rw007_tx_alloc(uint32_t wait_ms)
{
    pkt_t *p = NULL;
    if (xQueueReceive(s_tx_free, &p, pdMS_TO_TICKS(wait_ms)) != pdPASS) return NULL;
    return p->buffer;
}

void rw007_tx_submit(uint8_t *buf, uint16_t len)
{
    pkt_t *p = (pkt_t *)(buf - PKT_HDR);
    p->data_type = DT_STA_ETH;
    p->data_len = len;
    xQueueSend(s_tx_pending, &p, portMAX_DELAY);
    s_stats.tx_frames++;
    xEventGroupSetBits(s_evt, EVT_MASTER_DATA);
}

int rw007_send_eth(const void *frame, uint16_t len, uint32_t wait_ms)
{
    if (len > RW007_MAX_DATA_LEN) return -1;
    uint8_t *b = rw007_tx_alloc(wait_ms);
    if (!b) return -1;
    memcpy(b, frame, len);
    rw007_tx_submit(b, len);
    return 0;
}

static void dispatch(pkt_t *p)
{
    if (p->data_type == DT_STA_ETH) {
        s_stats.rx_frames++;
        if (s_eth_cb && p->data_len <= RW007_MAX_DATA_LEN) s_eth_cb(p->buffer, (uint16_t)p->data_len);
    } else if (p->data_type == DT_CB) {
        const resp_hdr_t *r = (const resp_hdr_t *)p->buffer;
        /* events carry {cmd=event, len, result, value[]} like responses */
        if (s_evt_cb) s_evt_cb(r->cmd, r->value, r->len);
    }
    xQueueSend(s_rx_free, &p, 0);
}

void rw007_poll(TickType_t wait_ticks)
{
    pkt_t *p;
    if (xQueueReceive(s_rx_ready, &p, wait_ticks) != pdPASS) return;
    do {
        if (p->data_type == DT_RESP) {
            const resp_hdr_t *r = (const resp_hdr_t *)p->buffer;
            if (r->cmd == s_wait_cmd) {
                memcpy(&s_resp_pkt, p, sizeof s_resp_pkt);
                s_wait_cmd = 0xFFFFFFFFUL;
                xSemaphoreGive(s_resp_sem);
            }
            xQueueSend(s_rx_free, &p, 0);
        } else {
            dispatch(p);
        }
    } while (xQueueReceive(s_rx_ready, &p, 0) == pdPASS);
}

int rw007_cmd(uint32_t cmd, const void *param, uint32_t param_len,
              void *out, uint32_t *out_len, uint32_t timeout_ms)
{
    int result = -100;
    if (param_len > RW007_MAX_DATA_LEN - 8) return -101;
    xSemaphoreTake(s_cmd_mutex, portMAX_DELAY);

    pkt_t *p = NULL;
    if (xQueueReceive(s_tx_free, &p, pdMS_TO_TICKS(1000)) != pdPASS) {
        xSemaphoreGive(s_cmd_mutex);
        return -102;
    }
    p->data_type = DT_CMD;
    memcpy(&p->buffer[0], &cmd, 4);
    memcpy(&p->buffer[4], &param_len, 4);
    if (param_len) memcpy(&p->buffer[8], param, param_len);
    p->data_len = 8 + param_len;

    xSemaphoreTake(s_resp_sem, 0);          /* drop stale */
    s_wait_cmd = cmd;
    xQueueSend(s_tx_pending, &p, portMAX_DELAY);
    xEventGroupSetBits(s_evt, EVT_MASTER_DATA);

    TickType_t start = xTaskGetTickCount();
    while ((xTaskGetTickCount() - start) < pdMS_TO_TICKS(timeout_ms)) {
        rw007_poll(pdMS_TO_TICKS(10));       /* keep events/frames flowing while we wait */
        if (xSemaphoreTake(s_resp_sem, 0) == pdTRUE) {
            const resp_hdr_t *r = (const resp_hdr_t *)s_resp_pkt.buffer;
            result = r->result;
            if (out && out_len) {
                uint32_t n = r->len;
                if (n > *out_len) n = *out_len;
                memcpy(out, r->value, n);
                *out_len = n;
            }
            break;
        }
    }
    s_wait_cmd = 0xFFFFFFFFUL;
    xSemaphoreGive(s_cmd_mutex);
    return result;
}

const rw007_stats_t *rw007_get_stats(void) { return &s_stats; }

/* ---- hardware bring-up ---- */

static void gpio_mode(GPIO_TypeDef *port, uint16_t pin, uint32_t mode, uint32_t pull, uint32_t af)
{
    GPIO_InitTypeDef g = {0};
    g.Pin = pin;
    g.Mode = mode;
    g.Pull = pull;
    g.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
    g.Alternate = af;
    HAL_GPIO_Init(port, &g);
}

int rw007_init(rw007_eth_rx_cb_t eth_cb, rw007_event_cb_t evt_cb)
{
    s_eth_cb = eth_cb;
    s_evt_cb = evt_cb;

    s_evt = xEventGroupCreate();
    s_cmd_mutex = xSemaphoreCreateMutex();
    s_resp_sem = xSemaphoreCreateBinary();
    s_tx_free = xQueueCreate(TX_POOL, sizeof(pkt_t *));
    s_tx_pending = xQueueCreate(TX_POOL, sizeof(pkt_t *));
    s_rx_free = xQueueCreate(RX_POOL, sizeof(pkt_t *));
    s_rx_ready = xQueueCreate(RX_POOL, sizeof(pkt_t *));
    if (!s_evt || !s_cmd_mutex || !s_resp_sem || !s_tx_free || !s_tx_pending || !s_rx_free || !s_rx_ready) return -1;
    for (int i = 0; i < TX_POOL; i++) { pkt_t *p = &s_tx_pkts[i]; xQueueSend(s_tx_free, &p, 0); }
    for (int i = 0; i < RX_POOL; i++) { pkt_t *p = &s_rx_pkts[i]; xQueueSend(s_rx_free, &p, 0); }

    __HAL_RCC_SPI2_CLK_ENABLE();
    /* Boot straps while in reset: BOOT0 = SCK (PB13) low, BOOT1 = CS (PF10) high -> run firmware. */
    gpio_mode(WIFI_SCK_PORT, WIFI_SCK_PIN, GPIO_MODE_OUTPUT_PP, GPIO_NOPULL, 0);
    HAL_GPIO_WritePin(WIFI_SCK_PORT, WIFI_SCK_PIN, GPIO_PIN_RESET);
    gpio_mode(WIFI_CS_PORT, WIFI_CS_PIN, GPIO_MODE_OUTPUT_PP, GPIO_PULLUP, 0);
    cs_high();
    gpio_mode(WIFI_RST_PORT, WIFI_RST_PIN, GPIO_MODE_OUTPUT_PP, GPIO_NOPULL, 0);
    gpio_mode(WIFI_INT_PORT, WIFI_INT_PIN, GPIO_MODE_INPUT, GPIO_PULLDOWN, 0);

    HAL_GPIO_WritePin(WIFI_RST_PORT, WIFI_RST_PIN, GPIO_PIN_RESET);
    vTaskDelay(pdMS_TO_TICKS(100));
    HAL_GPIO_WritePin(WIFI_RST_PORT, WIFI_RST_PIN, GPIO_PIN_SET);

    TickType_t t0 = xTaskGetTickCount();
    while (HAL_GPIO_ReadPin(WIFI_INT_PORT, WIFI_INT_PIN) == GPIO_PIN_RESET) {
        if ((xTaskGetTickCount() - t0) > pdMS_TO_TICKS(3000)) {
            LOGI("rw007", "module stayed busy (INT low) for 3 s after reset");
            return -2;
        }
        vTaskDelay(pdMS_TO_TICKS(5));
    }
    LOGI("rw007", "ready after reset: %lu ms", (unsigned long)(xTaskGetTickCount() - t0));
    vTaskDelay(pdMS_TO_TICKS(200));

    /* SPI2: master, mode 0, MSB first, 8-bit, APB1 42 MHz / 4 = 10.5 MHz */
    gpio_mode(WIFI_SCK_PORT, WIFI_SCK_PIN, GPIO_MODE_AF_PP, GPIO_NOPULL, GPIO_AF5_SPI2);
    gpio_mode(WIFI_MISO_PORT, WIFI_MISO_PIN, GPIO_MODE_AF_PP, GPIO_NOPULL, GPIO_AF5_SPI2);
    gpio_mode(WIFI_MOSI_PORT, WIFI_MOSI_PIN, GPIO_MODE_AF_PP, GPIO_NOPULL, GPIO_AF5_SPI2);
    s_hspi.Instance = WIFI_SPI;
    s_hspi.Init.Mode = SPI_MODE_MASTER;
    s_hspi.Init.Direction = SPI_DIRECTION_2LINES;
    s_hspi.Init.DataSize = SPI_DATASIZE_8BIT;
    s_hspi.Init.CLKPolarity = SPI_POLARITY_LOW;
    s_hspi.Init.CLKPhase = SPI_PHASE_1EDGE;
    s_hspi.Init.NSS = SPI_NSS_SOFT;
    s_hspi.Init.BaudRatePrescaler = SPI_BAUDRATEPRESCALER_4;
    s_hspi.Init.FirstBit = SPI_FIRSTBIT_MSB;
    s_hspi.Init.TIMode = SPI_TIMODE_DISABLE;
    s_hspi.Init.CRCCalculation = SPI_CRCCALCULATION_DISABLE;
    if (HAL_SPI_Init(&s_hspi) != HAL_OK) return -3;
    __HAL_SPI_ENABLE(&s_hspi);

    /* INT/BUSY: pull-up, falling edge -> EXTI15_10 (priority 6, may call FromISR APIs) */
    gpio_mode(WIFI_INT_PORT, WIFI_INT_PIN, GPIO_MODE_IT_FALLING, GPIO_PULLUP, 0);
    __HAL_GPIO_EXTI_CLEAR_IT(WIFI_INT_PIN);
    HAL_NVIC_SetPriority(EXTI15_10_IRQn, 6, 0);
    HAL_NVIC_EnableIRQ(EXTI15_10_IRQn);

    if (xTaskCreate(wifi_xfer_task, "wifi_xfer", 512, NULL, 4, NULL) != pdPASS) return -4;
    return 0;
}
