/* Cortex-M exception handlers. SVC/PendSV/SysTick are provided by the FreeRTOS port
 * (mapped in FreeRTOSConfig.h); TIM6_DAC_IRQHandler lives in hal_timebase_tim6.c. */
#include "stm32f4xx_hal.h"
#include "board_pins.h"
#include "log.h"

static void fault_halt(const char *what)
{
    __disable_irq();
    log_panic(what);
    /* Fast red blink = fatal fault (busy loop, no RTOS/HAL tick available). */
    for (;;) {
        LED_R_PORT->ODR ^= LED_R_PIN;
        for (volatile uint32_t i = 0; i < 2000000UL; i++) { }
    }
}

void NMI_Handler(void) { fault_halt("NMI"); }
void HardFault_Handler(void) { fault_halt("HardFault"); }
void MemManage_Handler(void) { fault_halt("MemManage"); }
void BusFault_Handler(void) { fault_halt("BusFault"); }
void UsageFault_Handler(void) { fault_halt("UsageFault"); }
void DebugMon_Handler(void) { }
