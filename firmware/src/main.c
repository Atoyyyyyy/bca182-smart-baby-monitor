/*
 * Smart Baby Monitor — RT-Spark (STM32F407ZGT6) firmware entry point.
 * STM32Cube HAL + FreeRTOS. Milestone M0: clock, console, LED blink task, health task.
 */
#include "stm32f4xx_hal.h"
#include "FreeRTOS.h"
#include "task.h"
#include "board_pins.h"
#include "app_config.h"
#include "log.h"
#include "net.h"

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

/* ---- Tasks ---- */

static TaskHandle_t s_blink_task;
static TaskHandle_t s_health_task;

static void BlinkTask(void *arg)
{
    TickType_t last = xTaskGetTickCount();
    uint32_t n = 0;
    for (;;) {
        HAL_GPIO_TogglePin(LED_R_PORT, LED_R_PIN);
        if ((++n % 2U) == 0U) HAL_GPIO_TogglePin(LED_B_PORT, LED_B_PIN);
        vTaskDelayUntil(&last, pdMS_TO_TICKS(BLINK_PERIOD_MS));
    }
}

static void HealthTask(void *arg)
{
    TickType_t last = xTaskGetTickCount();
    TickType_t prev = last;
    for (;;) {
        vTaskDelayUntil(&last, pdMS_TO_TICKS(HEALTH_PERIOD_MS));
        TickType_t now = xTaskGetTickCount();
        const net_status_t *ns = net_get_status();
        LOGI("health", "uptime=%lus period=%lums heap_free=%u heap_min=%u hwm(blink)=%lu hwm(health)=%lu net=%s rssi=%ld pub=%lu",
             (unsigned long)(now / configTICK_RATE_HZ), (unsigned long)(now - prev),
             (unsigned)xPortGetFreeHeapSize(), (unsigned)xPortGetMinimumEverFreeHeapSize(),
             (unsigned long)uxTaskGetStackHighWaterMark(s_blink_task),
             (unsigned long)uxTaskGetStackHighWaterMark(NULL),
             net_state_name(ns->state), (long)ns->rssi, (unsigned long)ns->publishes);
        prev = now;
    }
}

int main(void)
{
    HAL_Init();
    SystemClock_Config();
    Board_GPIO_Init();
    log_init();

    LOGI("boot", "%s %s (%s %s)", FW_NAME, FW_VERSION, __DATE__, __TIME__);
    LOGI("boot", "SYSCLK=%lu Hz source=%s, FreeRTOS %s, heap=%u B in CCM",
         (unsigned long)HAL_RCC_GetSysClockFreq(), s_clock_from_hsi ? "HSI(fallback)" : "HSE 8MHz",
         tskKERNEL_VERSION_NUMBER, (unsigned)configTOTAL_HEAP_SIZE);

    if (xTaskCreate(BlinkTask, "blink", STACK_BLINK, NULL, PRIO_BLINK, &s_blink_task) != pdPASS) Error_Handler();
    if (xTaskCreate(HealthTask, "health", STACK_HEALTH, NULL, PRIO_HEALTH, &s_health_task) != pdPASS) Error_Handler();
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
