/* lwIP architecture header for STM32F4 + newlib-nano (GCC). */
#ifndef LWIP_ARCH_CC_H
#define LWIP_ARCH_CC_H

#include <stdint.h>
#include <stdlib.h>

void lwip_port_diag(const char *fmt, ...);
void lwip_port_assert(const char *msg, const char *file, int line);

#define LWIP_PLATFORM_DIAG(x)   do { lwip_port_diag x; } while (0)
#define LWIP_PLATFORM_ASSERT(x) do { lwip_port_assert((x), __FILE__, __LINE__); } while (0)

#define LWIP_RAND()             ((u32_t)rand())

#endif /* LWIP_ARCH_CC_H */
