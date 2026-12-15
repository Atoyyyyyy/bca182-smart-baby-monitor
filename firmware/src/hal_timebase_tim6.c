/*
 * HAL timebase on TIM6 (1 kHz) so that SysTick is owned by the FreeRTOS kernel.
 * Adapted from STM32CubeF4 stm32f4xx_hal_timebase_tim_template.c (BSD-3-Clause, STMicroelectronics).
 */
#include "stm32f4xx_hal.h"

TIM_HandleTypeDef htim6;

HAL_StatusTypeDef HAL_InitTick(uint32_t TickPriority)
{
    RCC_ClkInitTypeDef clk;
    uint32_t flash_latency;
    uint32_t tim_clk;

    HAL_NVIC_SetPriority(TIM6_DAC_IRQn, TickPriority, 0U);
    HAL_NVIC_EnableIRQ(TIM6_DAC_IRQn);
    __HAL_RCC_TIM6_CLK_ENABLE();

    HAL_RCC_GetClockConfig(&clk, &flash_latency);
    tim_clk = HAL_RCC_GetPCLK1Freq();
    if (clk.APB1CLKDivider != RCC_HCLK_DIV1) tim_clk *= 2U;

    htim6.Instance = TIM6;
    htim6.Init.Prescaler = (tim_clk / 1000000U) - 1U; /* 1 MHz counter */
    htim6.Init.Period = 1000U - 1U;                   /* 1 kHz update  */
    htim6.Init.ClockDivision = 0;
    htim6.Init.CounterMode = TIM_COUNTERMODE_UP;
    htim6.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;
    if (HAL_TIM_Base_Init(&htim6) != HAL_OK) return HAL_ERROR;
    uwTickPrio = TickPriority;
    return HAL_TIM_Base_Start_IT(&htim6);
}

void HAL_SuspendTick(void) { __HAL_TIM_DISABLE_IT(&htim6, TIM_IT_UPDATE); }
void HAL_ResumeTick(void) { __HAL_TIM_ENABLE_IT(&htim6, TIM_IT_UPDATE); }

void TIM6_DAC_IRQHandler(void) { HAL_TIM_IRQHandler(&htim6); }

void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef *htim)
{
    if (htim->Instance == TIM6) HAL_IncTick();
}
