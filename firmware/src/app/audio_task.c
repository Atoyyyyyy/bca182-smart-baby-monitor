/*
 * audio_task.c - onboard microphone capture (ES8388 -> I2S3ext -> DMA) and streaming to the backend.
 *
 *  I2S3 (SPI3) = master TX, generates MCLK (PC7) / CK (PB3) / WS (PA15) for the codec (slave).
 *  I2S3ext     = slave RX on PB4, full-duplex partner, read by DMA1 Stream2 Ch2 (circular, 2 halves).
 *  DMA HT/TC ISR (NVIC prio AUDIO_DMA_IRQ_PRIO >= configMAX_SYSCALL 5) -> xTaskNotifyFromISR -> AudioTask.
 *  AudioTask (PRIO_AUDIO): picks the mic channel, builds 1 s windows at 8 kHz (= the model's 0-4 kHz band),
 *  measures DMA-ISR -> task latency (DWT, FW-11), and hands complete windows to AudioTxTask.
 *  AudioTxTask (PRIO_AUDIO_TX): splits a window into 16 MQTT messages on babymon/<dev>/audio
 *  (binary header "BMA1", see backend/api/app/audio.py). Only windows above the adaptive gate (room noise
 *  floor + 6 dB, clamped to -50..-30 dBFS) and the next AUDIO_HOLD_WINDOWS-1 windows are sent
 *  (privacy + bandwidth); audio is never stored on the device.
 */
#include <math.h>
#include <string.h>
#include "app.h"
#include "app_config.h"
#include "board_pins.h"
#include "es8388.h"
#include "log.h"
#include "net.h"
#include "soft_i2c.h"
#include "stm32f4xx_hal.h"
#include "task.h"
#include "watchdog.h"

#define FRAMES_PER_HALF  256                         /* 32 ms at 8 kHz */
#define DMA_HALFWORDS    (FRAMES_PER_HALF * 2 * 2)   /* stereo, two halves */
#define WIN_SAMPLES      AUDIO_SR                    /* 1 s */
#define CHUNK_SAMPLES    500
#define CHUNKS           (WIN_SAMPLES / CHUNK_SAMPLES)

static I2S_HandleTypeDef s_i2s;
static DMA_HandleTypeDef s_dma;
static DMA_HandleTypeDef s_dma_tx;
static uint16_t s_zero[2];                                 /* SRAM: fed to the master TX forever */
static int16_t s_rx[DMA_HALFWORDS] __attribute__((aligned(4)));   /* main SRAM: DMA-reachable */
static int16_t s_win[2][WIN_SAMPLES];
static volatile uint8_t s_win_busy[2];
static uint64_t s_win_ts[2];
static uint32_t s_win_id[2];
static TaskHandle_t s_audio_task;
static QueueHandle_t s_txq;
static volatile uint32_t s_isr_cyc;
static TickType_t s_loud_last;
static float s_lv[AUDIO_FLOOR_WINDOWS];   /* last 60 window levels (dBFS) */
static uint32_t s_lv_n;

audio_stats_t g_audio;

/* ------------------------------------------------------------ DMA ISR */
static void on_half(DMA_HandleTypeDef *h)
{
    (void)h;
    BaseType_t w = pdFALSE;
    s_isr_cyc = DWT->CYCCNT;
    xTaskNotifyFromISR(s_audio_task, 1u, eSetBits, &w);
    portYIELD_FROM_ISR(w);
}

static void on_full(DMA_HandleTypeDef *h)
{
    (void)h;
    BaseType_t w = pdFALSE;
    s_isr_cyc = DWT->CYCCNT;
    xTaskNotifyFromISR(s_audio_task, 2u, eSetBits, &w);
    portYIELD_FROM_ISR(w);
}

void DMA1_Stream2_IRQHandler(void) { HAL_DMA_IRQHandler(&s_dma); }

/* ------------------------------------------------------------ I2S3 full duplex + DMA */
static int i2s_start(void)
{
    GPIO_InitTypeDef g = {0};
    RCC_PeriphCLKInitTypeDef pc = {0};
    pc.PeriphClockSelection = RCC_PERIPHCLK_I2S;
    pc.PLLI2S.PLLI2SN = 256;                       /* 1 MHz * 256 / 5 = 51.2 MHz -> 8000 Hz exact with MCLK */
    pc.PLLI2S.PLLI2SR = 5;
    if (HAL_RCCEx_PeriphCLKConfig(&pc) != HAL_OK) return -1;

    __HAL_RCC_SPI3_CLK_ENABLE();
    __HAL_RCC_DMA1_CLK_ENABLE();
    g.Mode = GPIO_MODE_AF_PP;
    g.Pull = GPIO_NOPULL;
    g.Speed = GPIO_SPEED_FREQ_HIGH;
    g.Alternate = GPIO_AF6_SPI3;
    g.Pin = I2S3_CK_PIN | I2S3_SD_PIN;  HAL_GPIO_Init(GPIOB, &g);
    g.Pin = I2S3_WS_PIN;                HAL_GPIO_Init(I2S3_WS_PORT, &g);
    g.Pin = I2S3_MCK_PIN;               HAL_GPIO_Init(I2S3_MCK_PORT, &g);
    g.Alternate = GPIO_AF7_I2S3ext;     /* I2S3ext_SD on PB4 is AF7 */
    g.Pin = I2S3_EXTSD_PIN;             HAL_GPIO_Init(GPIOB, &g);

    s_i2s.Instance = SPI3;
    s_i2s.Init.Mode = I2S_MODE_MASTER_TX;
    s_i2s.Init.Standard = I2S_STANDARD_PHILIPS;
    s_i2s.Init.DataFormat = I2S_DATAFORMAT_16B;
    s_i2s.Init.MCLKOutput = I2S_MCLKOUTPUT_ENABLE;
    s_i2s.Init.AudioFreq = AUDIO_SR;
    s_i2s.Init.CPOL = I2S_CPOL_LOW;
    s_i2s.Init.ClockSource = I2S_CLOCK_PLL;
    s_i2s.Init.FullDuplexMode = I2S_FULLDUPLEXMODE_ENABLE;
    if (HAL_I2S_Init(&s_i2s) != HAL_OK) return -2;

    s_dma.Instance = DMA1_Stream2;
    s_dma.Init.Channel = DMA_CHANNEL_2;            /* I2S3_EXT_RX */
    s_dma.Init.Direction = DMA_PERIPH_TO_MEMORY;
    s_dma.Init.PeriphInc = DMA_PINC_DISABLE;
    s_dma.Init.MemInc = DMA_MINC_ENABLE;
    s_dma.Init.PeriphDataAlignment = DMA_PDATAALIGN_HALFWORD;
    s_dma.Init.MemDataAlignment = DMA_MDATAALIGN_HALFWORD;
    s_dma.Init.Mode = DMA_CIRCULAR;
    s_dma.Init.Priority = DMA_PRIORITY_HIGH;
    s_dma.Init.FIFOMode = DMA_FIFOMODE_DISABLE;
    if (HAL_DMA_Init(&s_dma) != HAL_OK) return -3;
    s_dma.XferHalfCpltCallback = on_half;
    s_dma.XferCpltCallback = on_full;
    HAL_NVIC_SetPriority(DMA1_Stream2_IRQn, AUDIO_DMA_IRQ_PRIO, 0);   /* NOT the BSP's priority 0 (FW-1) */
    HAL_NVIC_EnableIRQ(DMA1_Stream2_IRQn);
    if (HAL_DMA_Start_IT(&s_dma, (uint32_t)&I2S3ext->DR, (uint32_t)s_rx, DMA_HALFWORDS) != HAL_OK) return -4;

    /* The master only keeps clocking while it has data to send (verified on hardware: with a single
     * DR write the bus stopped after one frame), so feed it zeros forever via circular TX DMA. */
    s_dma_tx.Instance = DMA1_Stream5;
    s_dma_tx.Init.Channel = DMA_CHANNEL_0;         /* SPI3_TX */
    s_dma_tx.Init.Direction = DMA_MEMORY_TO_PERIPH;
    s_dma_tx.Init.PeriphInc = DMA_PINC_DISABLE;
    s_dma_tx.Init.MemInc = DMA_MINC_DISABLE;
    s_dma_tx.Init.PeriphDataAlignment = DMA_PDATAALIGN_HALFWORD;
    s_dma_tx.Init.MemDataAlignment = DMA_MDATAALIGN_HALFWORD;
    s_dma_tx.Init.Mode = DMA_CIRCULAR;
    s_dma_tx.Init.Priority = DMA_PRIORITY_MEDIUM;
    s_dma_tx.Init.FIFOMode = DMA_FIFOMODE_DISABLE;
    if (HAL_DMA_Init(&s_dma_tx) != HAL_OK) return -5;
    if (HAL_DMA_Start(&s_dma_tx, (uint32_t)s_zero, (uint32_t)&SPI3->DR, 2) != HAL_OK) return -6;
    SPI3->CR2 |= SPI_CR2_TXDMAEN;

    I2S3ext->CR2 |= SPI_CR2_RXDMAEN;
    I2S3ext->I2SCFGR |= SPI_I2SCFGR_I2SE;          /* slave first ... */
    SPI3->I2SCFGR |= SPI_I2SCFGR_I2SE;             /* ... then the master starts the clocks */
    return 0;
}

/* ------------------------------------------------------------ transmit task */
static void AudioTxTask(void *arg)
{
    (void)arg;
    static uint8_t msg[24 + CHUNK_SAMPLES * 2];
    uint8_t b;
    for (;;) {
        if (xQueueReceive(s_txq, &b, portMAX_DELAY) != pdPASS) continue;
        const uint32_t t0 = xTaskGetTickCount();
        int ok = 1;
        for (uint16_t i = 0; i < CHUNKS && ok; i++) {
            uint8_t *p = msg;
            memcpy(p, "BMA1", 4); p += 4;
            memcpy(p, &s_win_id[b], 4); p += 4;            /* little-endian MCU = wire format */
            memcpy(p, &i, 2); p += 2;
            const uint16_t n = CHUNKS, sr = AUDIO_SR;
            memcpy(p, &n, 2); p += 2;
            memcpy(p, &sr, 2); p += 2;
            *p++ = 1; *p++ = 0;                             /* fmt PCM16LE, reserved */
            memcpy(p, &s_win_ts[b], 8); p += 8;
            memcpy(p, &s_win[b][i * CHUNK_SAMPLES], CHUNK_SAMPLES * 2);
            int tries = 0;
            while (!net_publish("audio", msg, (uint16_t)sizeof msg, 0, false)) {
                if (++tries > 60 || net_get_status()->state != NET_ST_ONLINE) { ok = 0; break; }
                vTaskDelay(pdMS_TO_TICKS(10));              /* publish pool busy: back off */
            }
        }
        if (ok) g_audio.windows_sent++; else g_audio.windows_dropped++;
        g_audio.last_tx_ms = (xTaskGetTickCount() - t0) * portTICK_PERIOD_MS;
        s_win_busy[b] = 0;                                  /* buffer may be refilled */
    }
}

/* ------------------------------------------------------------ capture task */
static void AudioTask(void *arg)
{
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(1500));                        /* let SensorTask init the shared I2C bus */
    if (es8388_init_adc(AUDIO_ES_INPUT, AUDIO_ES_PGA) != 0) {
        g_audio.fault = 1;
        LOGI("audio", "codec init failed: audio disabled (fault flag set)");
        wd_release(WD_AUDIO);
        vTaskDelete(NULL);
    }
    const int r = i2s_start();
    LOGI("audio", "I2S3 full-duplex %s (rc=%d), fs=%u Hz", r ? "FAILED" : "running", r, (unsigned)AUDIO_SR);
    if (r) { g_audio.fault = 1; wd_release(WD_AUDIO); vTaskDelete(NULL); }

    int ch = AUDIO_MIC_CHANNEL;                              /* 0 = L, 1 = R, 2 = auto */
    double e_ch[2] = { 0, 0 };
    uint32_t calib = 0, wpos = 0, win_id = 1, loud_hold = 0;
    uint8_t cur = 0;
    double acc = 0;
    int16_t peak = 0;
    for (;;) {
        uint32_t bits = 0;
        const BaseType_t got = xTaskNotifyWait(0, 0xFFFFFFFFu, &bits, pdMS_TO_TICKS(500));
        wd_checkin(WD_AUDIO);
        if (got != pdTRUE) {
            g_audio.dma_timeouts++;
            continue;
        }
        const uint32_t lat = (DWT->CYCCNT - s_isr_cyc) / (SystemCoreClock / 1000000U);
        if (lat > g_audio.isr_latency_us_max) g_audio.isr_latency_us_max = lat;
        if ((bits & 3u) == 3u) g_audio.overruns++;           /* both halves pending: we were late */
        const int16_t *src = &s_rx[(bits & 2u) ? DMA_HALFWORDS / 2 : 0];

        if (ch == 2) {                                       /* auto-select the channel carrying the mic */
            for (int i = 0; i < FRAMES_PER_HALF; i++) {
                e_ch[0] += (double)src[2 * i] * src[2 * i];
                e_ch[1] += (double)src[2 * i + 1] * src[2 * i + 1];
            }
            if (++calib >= 62) {                             /* ~2 s */
                ch = e_ch[1] > e_ch[0] ? 1 : 0;
                LOGI("audio", "mic channel auto-select: L rms=%ld R rms=%ld -> %s",
                     (long)sqrt(e_ch[0] / (calib * FRAMES_PER_HALF)), (long)sqrt(e_ch[1] / (calib * FRAMES_PER_HALF)),
                     ch ? "RIGHT" : "LEFT");
                g_audio.channel = (uint8_t)ch;
                g_audio.isr_latency_us_max = 0;              /* measure steady state only */
                g_audio.overruns = 0;
            }
            continue;
        }
        if (s_win_busy[cur]) {                               /* transmitter still owns it: drop this half */
            g_audio.windows_dropped++;
            continue;
        }
        if (wpos == 0) s_win_ts[cur] = net_time_ms();
        for (int i = 0; i < FRAMES_PER_HALF && wpos < WIN_SAMPLES; i++) {
            int32_t v32 = (int32_t)src[2 * i + ch] * AUDIO_DIGITAL_GAIN;
            if (v32 > 32767) { v32 = 32767; g_audio.clipped++; }
            else if (v32 < -32768) { v32 = -32768; g_audio.clipped++; }
            const int16_t v = (int16_t)v32;
            s_win[cur][wpos++] = v;
            acc += (double)v * v;
            const int16_t a = (int16_t)(v < 0 ? (v == -32768 ? 32767 : -v) : v);
            if (a > peak) peak = a;
        }
        if (wpos >= WIN_SAMPLES) {
            const float rms = (float)sqrt(acc / WIN_SAMPLES) / 32768.0f;
            g_audio.level_dbfs = rms > 1e-6f ? 20.0f * log10f(rms) : -120.0f;
            g_audio.peak = peak;
            g_audio.windows++;
            /* adaptive floor = quietest window of the last minute (a fan or other steady noise is never sent) */
            s_lv[s_lv_n++ % AUDIO_FLOOR_WINDOWS] = g_audio.level_dbfs;
            float fl = 0.0f;
            for (uint32_t k = 0; k < (s_lv_n < AUDIO_FLOOR_WINDOWS ? s_lv_n : AUDIO_FLOOR_WINDOWS); k++)
                if (k == 0 || s_lv[k] < fl) fl = s_lv[k];
            float gate = fl + AUDIO_FLOOR_MARGIN_DB;
            const float gmin = 20.0f * log10f(AUDIO_SEND_RMS);
            if (gate < gmin) gate = gmin;
            if (gate > AUDIO_GATE_MAX_DBFS) gate = AUDIO_GATE_MAX_DBFS;
            g_audio.floor_dbfs = fl;
            g_audio.gate_dbfs = gate;
            if (g_audio.level_dbfs >= gate) loud_hold = AUDIO_HOLD_WINDOWS;
            if (rms >= AUDIO_LOUD_RMS && net_get_status()->state != NET_ST_ONLINE &&
                (xTaskGetTickCount() - s_loud_last) > pdMS_TO_TICKS(AUDIO_LOUD_REPEAT_MS)) {
                s_loud_last = xTaskGetTickCount();             /* ML-9: offline -> "loud sound", never "cry" */
                app_msg_t lm = { .type = MSG_LOUD };
                lm.u.loud.dbfs = (int16_t)g_audio.level_dbfs;
                app_post(&lm);
            }
            const bool send = loud_hold > 0 && net_get_status()->state == NET_ST_ONLINE;
            if (loud_hold) loud_hold--;
            if (send) {
                s_win_id[cur] = win_id++;
                s_win_busy[cur] = 1;
                xQueueSend(s_txq, &cur, 0);
                cur ^= 1u;
            } else {
                g_audio.windows_quiet++;
            }
            wpos = 0;
            acc = 0;
            peak = 0;
        }
    }
}

void audio_task_start(void)
{
    s_txq = xQueueCreate(2, sizeof(uint8_t));
    configASSERT(s_txq);
    if (xTaskCreate(AudioTask, "audio", STACK_AUDIO, NULL, PRIO_AUDIO, &s_audio_task) != pdPASS) configASSERT(0);
    if (xTaskCreate(AudioTxTask, "audio_tx", STACK_AUDIO_TX, NULL, PRIO_AUDIO_TX, NULL) != pdPASS) configASSERT(0);
}
