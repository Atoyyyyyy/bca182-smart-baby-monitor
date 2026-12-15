/*
 * Smart Baby Monitor — RT-Spark (STM32F407ZGT6) firmware entry point.
 * STM32Cube HAL + FreeRTOS. Tasks: SensorTask, EventMgrTask, UiTask (src/app), NetTask + wifi_xfer
 * (src/net), HealthTask (here). See docs/ARCHITECTURE.md for priorities/periods/stacks.
 */
#include <stdio.h>
#include "stm32f4xx_hal.h"
#include "FreeRTOS.h"
#include "task.h"
#include "board_pins.h"
#include "app_config.h"
#include "log.h"
#include "net.h"
#include "app.h"
#include "watchdog.h"
#include "soft_i2c.h"

/* FreeRTOS heap in 64 KB CCM RAM (CPU-only, not DMA-reachable) to keep main SRAM for
 * DMA buffers, Wi-Fi/lwIP and audio. configAPPLICATION_ALLOCATED_HEAP = 1. */
uint8_t ucHeap[configTOTAL_HEAP_SIZE] __attribute__((section(".ccmram"), aligned(8)));

static volatile uint8_t s_clock_from_hsi; /* 1 if HSE failed to start */

void Error_Handler(void)
{
    __disable_irq();
    log_panic("Error_Handler");
    for (;;) { }
}

/* 168 MHz from HSE 8 MHz (PLLM=8, N=336, P=2, Q=7 -> 48 MHz USB/SDIO).
 * Falls back to HSI 16 MHz with the same VCO if the crystal does not start. */
static void SystemClock_Config(void)
{
    RCC_OscInitTypeDef osc = {0};
    RCC_ClkInitTypeDef clk = {0};

    __HAL_RCC_PWR_CLK_ENABLE();
    __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE1);

    osc.OscillatorType = RCC_OSCILLATORTYPE_HSE | RCC_OSCILLATORTYPE_LSI;
    osc.HSEState = RCC_HSE_ON;
    osc.LSIState = RCC_LSI_ON; /* for IWDG */
    osc.PLL.PLLState = RCC_PLL_ON;
    osc.PLL.PLLSource = RCC_PLLSOURCE_HSE;
    osc.PLL.PLLM = 8;
    osc.PLL.PLLN = 336;
    osc.PLL.PLLP = RCC_PLLP_DIV2;
    osc.PLL.PLLQ = 7;
    if (HAL_RCC_OscConfig(&osc) != HAL_OK) {
        s_clock_from_hsi = 1;
        osc.OscillatorType = RCC_OSCILLATORTYPE_HSI;
        osc.HSEState = RCC_HSE_OFF;
        osc.HSIState = RCC_HSI_ON;
        osc.HSICalibrationValue = RCC_HSICALIBRATION_DEFAULT;
        osc.PLL.PLLSource = RCC_PLLSOURCE_HSI;
        osc.PLL.PLLM = 16;
        if (HAL_RCC_OscConfig(&osc) != HAL_OK) Error_Handler();
    }

    clk.ClockType = RCC_CLOCKTYPE_HCLK | RCC_CLOCKTYPE_SYSCLK | RCC_CLOCKTYPE_PCLK1 | RCC_CLOCKTYPE_PCLK2;
    clk.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
    clk.AHBCLKDivider = RCC_SYSCLK_DIV1;  /* 168 MHz */
    clk.APB1CLKDivider = RCC_HCLK_DIV4;   /*  42 MHz (timers 84 MHz) */
    clk.APB2CLKDivider = RCC_HCLK_DIV2;   /*  84 MHz (timers 168 MHz) */
    if (HAL_RCC_ClockConfig(&clk, FLASH_LATENCY_5) != HAL_OK) Error_Handler();
}

static void Board_GPIO_Init(void)
{
    GPIO_InitTypeDef g = {0};
    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_GPIOB_CLK_ENABLE();
    __HAL_RCC_GPIOC_CLK_ENABLE();
    __HAL_RCC_GPIOD_CLK_ENABLE();
    __HAL_RCC_GPIOE_CLK_ENABLE();
    __HAL_RCC_GPIOF_CLK_ENABLE();
    __HAL_RCC_GPIOG_CLK_ENABLE();

    HAL_GPIO_WritePin(LED_R_PORT, LED_R_PIN, GPIO_PIN_SET);
    HAL_GPIO_WritePin(LED_B_PORT, LED_B_PIN, GPIO_PIN_SET);
    g.Pin = LED_R_PIN | LED_B_PIN;
    g.Mode = GPIO_MODE_OUTPUT_PP;
    g.Pull = GPIO_NOPULL;
    g.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(GPIOF, &g);
}

/* ---- Reset cause (reported in the boot event, FW-12 evidence) ---- */
const char *g_reset_cause = "unknown";

static void read_reset_cause(void)
{
    if (__HAL_RCC_GET_FLAG(RCC_FLAG_IWDGRST))      g_reset_cause = "watchdog (IWDG)";
    else if (__HAL_RCC_GET_FLAG(RCC_FLAG_WWDGRST)) g_reset_cause = "window watchdog";
    else if (__HAL_RCC_GET_FLAG(RCC_FLAG_SFTRST))  g_reset_cause = "software/debugger";
    else if (__HAL_RCC_GET_FLAG(RCC_FLAG_PORRST))  g_reset_cause = "power-on";
    else if (__HAL_RCC_GET_FLAG(RCC_FLAG_BORRST))  g_reset_cause = "brown-out";
    else if (__HAL_RCC_GET_FLAG(RCC_FLAG_PINRST))  g_reset_cause = "reset button";
    __HAL_RCC_CLEAR_RESET_FLAGS();
}

/* ---- HealthTask: runtime metrics every HEALTH_PERIOD_MS (FW-11) ---- */
static void HealthTask(void *arg)
{
    (void)arg;
    static TaskStatus_t ts[16];
    char hw[220];
    app_state_t st;
    TickType_t last = xTaskGetTickCount();
    uint32_t sec = 0;
    wd_start();
    for (;;) {
        vTaskDelayUntil(&last, pdMS_TO_TICKS(1000));   /* 1 s: services the watchdog (FW-12) */
        wd_service();
        if (++sec < HEALTH_PERIOD_MS / 1000U) continue;
        sec = 0;
        const net_status_t *ns = net_get_status();
        app_get(&st);
        LOGI("health", "up=%lus heap=%u min=%u net=%s rssi=%ld pub=%lu fail=%lu | sensor period=%luus jitter_max=%luus err=%lu | ev queued=%lu sent=%lu pending=%lu dropped=%lu qdrop=%lu",
             (unsigned long)(xTaskGetTickCount() / configTICK_RATE_HZ),
             (unsigned)xPortGetFreeHeapSize(), (unsigned)xPortGetMinimumEverFreeHeapSize(),
             net_state_name(ns->state), (long)ns->rssi, (unsigned long)ns->publishes, (unsigned long)ns->publish_fail,
             (unsigned long)st.sensor_period_us, (unsigned long)st.sensor_jitter_us_max, (unsigned long)st.sensor_err,
             (unsigned long)st.ev_queued, (unsigned long)st.ev_sent, (unsigned long)st.ev_pending,
             (unsigned long)st.ev_dropped, (unsigned long)st.q_drops);
        LOGI("health", "audio ch=%u fault=%u windows=%lu sent=%lu quiet=%lu dropped=%lu overruns=%lu level=%lddBFS peak=%d isr->task max=%luus tx=%lums clipped=%lu floor=%lddBFS gate=%lddBFS",
             g_audio.channel, g_audio.fault, (unsigned long)g_audio.windows, (unsigned long)g_audio.windows_sent,
             (unsigned long)g_audio.windows_quiet, (unsigned long)g_audio.windows_dropped, (unsigned long)g_audio.overruns,
             (long)g_audio.level_dbfs, (int)g_audio.peak, (unsigned long)g_audio.isr_latency_us_max, (unsigned long)g_audio.last_tx_ms, (unsigned long)g_audio.clipped,
             (long)g_audio.floor_dbfs, (long)g_audio.gate_dbfs);
        const UBaseType_t n = uxTaskGetSystemState(ts, 16, NULL);
        int k = snprintf(hw, sizeof hw, "stack HWM (words free):");
        for (UBaseType_t i = 0; i < n && k > 0 && k < (int)sizeof hw; i++) {
            k += snprintf(hw + k, sizeof hw - (size_t)k, " %s=%u", ts[i].pcTaskName, (unsigned)ts[i].usStackHighWaterMark);
        }
        LOGI("health", "%s", hw);
        LOGI("health", "wdog worst check-in gap ms: sensor=%lu eventmgr=%lu ui=%lu net=%lu audio=%lu",
             (unsigned long)wd_worst_gap_ms(WD_SENSOR), (unsigned long)wd_worst_gap_ms(WD_EVENT),
             (unsigned long)wd_worst_gap_ms(WD_UI), (unsigned long)wd_worst_gap_ms(WD_NET),
             (unsigned long)wd_worst_gap_ms(WD_AUDIO));
    }
}

int main(void)
{
    HAL_Init();
    SystemClock_Config();
    Board_GPIO_Init();
    read_reset_cause();
    dwt_init();
    log_init();

    LOGI("boot", "%s %s (%s %s)", FW_NAME, FW_VERSION, __DATE__, __TIME__);
    LOGI("boot", "SYSCLK=%lu Hz source=%s, FreeRTOS %s, heap=%u B in CCM, reset=%s",
         (unsigned long)HAL_RCC_GetSysClockFreq(), s_clock_from_hsi ? "HSI(fallback)" : "HSE 8MHz",
         tskKERNEL_VERSION_NUMBER, (unsigned)configTOTAL_HEAP_SIZE, g_reset_cause);

    if (xTaskCreate(HealthTask, "health", STACK_HEALTH, NULL, PRIO_HEALTH, NULL) != pdPASS) Error_Handler();
    app_start();
    net_start();

    LOGI("boot", "starting scheduler");
    vTaskStartScheduler();
    Error_Handler(); /* only reached if the idle/timer task could not be created */
    return 0;
}

/* ---- FreeRTOS hooks ---- */

void vApplicationStackOverflowHook(TaskHandle_t task, char *name)
{
    __disable_irq();
    log_panic("stack overflow in task:");
    log_panic(name);
    for (;;) { }
}

void vApplicationMallocFailedHook(void)
{
    __disable_irq();
    log_panic("FreeRTOS malloc failed");
    for (;;) { }
}

void vAssertCalled(const char *file, int line)
{
    __disable_irq();
    log_panic("configASSERT failed:");
    log_panic(file);
    (void)line;
    for (;;) { }
}
