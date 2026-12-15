/* Console logger: USART1 @115200 via ST-LINK VCP. */
#include "log.h"
#include "board_pins.h"
#include "FreeRTOS.h"
#include "semphr.h"
#include "task.h"
#include <stdio.h>
#include <string.h>

UART_HandleTypeDef g_console_uart;
static SemaphoreHandle_t s_log_mutex;

void log_init(void)
{
    g_console_uart.Instance = CONSOLE_UART;
    g_console_uart.Init.BaudRate = CONSOLE_BAUD;
    g_console_uart.Init.WordLength = UART_WORDLENGTH_8B;
    g_console_uart.Init.StopBits = UART_STOPBITS_1;
    g_console_uart.Init.Parity = UART_PARITY_NONE;
    g_console_uart.Init.Mode = UART_MODE_TX_RX;
    g_console_uart.Init.HwFlowCtl = UART_HWCONTROL_NONE;
    g_console_uart.Init.OverSampling = UART_OVERSAMPLING_16;
    (void)HAL_UART_Init(&g_console_uart);
    s_log_mutex = xSemaphoreCreateMutex();
}

static void uart_write(const char *s, size_t n)
{
    (void)HAL_UART_Transmit(&g_console_uart, (uint8_t *)s, (uint16_t)n, 100);
}

void log_printf(const char *tag, const char *fmt, ...)
{
    char buf[192];
    uint32_t ms = HAL_GetTick();
    int n = snprintf(buf, sizeof buf, "[%6lu.%03lu] %-6s ", (unsigned long)(ms / 1000U),
                     (unsigned long)(ms % 1000U), tag);
    va_list ap;
    va_start(ap, fmt);
    if (n > 0 && n < (int)sizeof buf) {
        n += vsnprintf(buf + n, sizeof buf - (size_t)n, fmt, ap);
    }
    va_end(ap);
    if (n < 0) return;
    if (n > (int)sizeof buf - 3) n = (int)sizeof buf - 3;
    buf[n++] = '\r';
    buf[n++] = '\n';

    const int rtos = (xTaskGetSchedulerState() == taskSCHEDULER_RUNNING) && s_log_mutex;
    if (rtos) xSemaphoreTake(s_log_mutex, portMAX_DELAY);
    uart_write(buf, (size_t)n);
    if (rtos) xSemaphoreGive(s_log_mutex);
}

void log_panic(const char *msg)
{
    uart_write("\r\n!!! ", 6);
    uart_write(msg, strlen(msg));
    uart_write("\r\n", 2);
}
