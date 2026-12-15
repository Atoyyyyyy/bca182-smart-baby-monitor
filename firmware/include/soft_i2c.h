/*
 * soft_i2c.h - bit-banged I2C master on GPIO (open-drain), ~100 kHz, DWT-timed.
 * Used for both sensor buses: AHT21 on PE0/PE1 (no HW I2C on those pins) and the shared
 * AP3216C/ICM20608/ES8388 bus on PF1/PF0. Each bus has its own FreeRTOS mutex (FW-3).
 * Written for this project (no RT-Thread code).
 */
#ifndef SOFT_I2C_H
#define SOFT_I2C_H

#include <stddef.h>
#include <stdint.h>
#include "stm32f4xx_hal.h"
#include "FreeRTOS.h"
#include "semphr.h"

typedef struct {
    GPIO_TypeDef *scl_port;
    uint16_t scl_pin;
    GPIO_TypeDef *sda_port;
    uint16_t sda_pin;
    uint32_t half_us;          /* half SCL period in us (5 -> ~100 kHz) */
    const char *name;
    SemaphoreHandle_t lock;
    uint32_t nacks;            /* diagnostic counter */
} sw_i2c_t;

extern sw_i2c_t g_i2c_aht;     /* AHT21 bus */
extern sw_i2c_t g_i2c_sbus;    /* AP3216C + ICM20608 (+ ES8388) bus */

void dwt_init(void);
void delay_us(uint32_t us);
static inline uint32_t dwt_cycles(void) { return DWT->CYCCNT; }

void sw_i2c_init(sw_i2c_t *b);
/* All transfer functions take the bus mutex internally. Return 0 on success, -1 on NACK. */
int sw_i2c_probe(sw_i2c_t *b, uint8_t addr7);
int sw_i2c_write(sw_i2c_t *b, uint8_t addr7, const uint8_t *data, size_t n);
int sw_i2c_read(sw_i2c_t *b, uint8_t addr7, uint8_t *data, size_t n);
int sw_i2c_write_reg(sw_i2c_t *b, uint8_t addr7, uint8_t reg, uint8_t val);
int sw_i2c_read_regs(sw_i2c_t *b, uint8_t addr7, uint8_t reg, uint8_t *data, size_t n);

#endif /* SOFT_I2C_H */
