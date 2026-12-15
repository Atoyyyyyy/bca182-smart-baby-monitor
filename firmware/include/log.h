#ifndef LOG_H
#define LOG_H

#include <stdarg.h>
#include <stdint.h>

/* Console logger on USART1 (ST-LINK VCP). Thread-safe after the scheduler starts. */
void log_init(void);
void log_printf(const char *tag, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
/* Polling, lock-free output for fault handlers / asserts (interrupts may be disabled). */
void log_panic(const char *msg);

#define LOGI(tag, ...) log_printf(tag, __VA_ARGS__)

#endif /* LOG_H */
