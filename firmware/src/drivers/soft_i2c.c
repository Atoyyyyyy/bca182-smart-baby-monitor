/*
 * soft_i2c.c - bit-banged I2C master (see soft_i2c.h). Written for this project.
 */
#include "soft_i2c.h"
#include "board_pins.h"
#include "task.h"

sw_i2c_t g_i2c_aht  = { AHT_SCL_PORT,  AHT_SCL_PIN,  AHT_SDA_PORT,  AHT_SDA_PIN,  5, "aht",  NULL, 0 };
sw_i2c_t g_i2c_sbus = { SBUS_SCL_PORT, SBUS_SCL_PIN, SBUS_SDA_PORT, SBUS_SDA_PIN, 5, "sbus", NULL, 0 };

void dwt_init(void)
{
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CYCCNT = 0;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
}

void delay_us(uint32_t us)
{
    const uint32_t start = DWT->CYCCNT;
    const uint32_t ticks = us * (SystemCoreClock / 1000000U);
    while ((DWT->CYCCNT - start) < ticks) {
    }
}

#define SCL_H(b)  ((b)->scl_port->BSRR = (b)->scl_pin)
#define SCL_L(b)  ((b)->scl_port->BSRR = (uint32_t)(b)->scl_pin << 16)
#define SDA_H(b)  ((b)->sda_port->BSRR = (b)->sda_pin)
#define SDA_L(b)  ((b)->sda_port->BSRR = (uint32_t)(b)->sda_pin << 16)
#define SDA_IN(b) (((b)->sda_port->IDR & (b)->sda_pin) != 0U)
#define SCL_IN(b) (((b)->scl_port->IDR & (b)->scl_pin) != 0U)

static inline void hd(const sw_i2c_t *b) { delay_us(b->half_us); }

static void scl_release(sw_i2c_t *b)
{
    SCL_H(b);
    for (uint32_t t = 0; !SCL_IN(b) && t < 500U; t++) {   /* honour clock stretching, max ~0.5 ms */
        delay_us(1);
    }
}

static void i2c_start(sw_i2c_t *b)
{
    SDA_H(b); scl_release(b); hd(b);
    SDA_L(b); hd(b);
    SCL_L(b); hd(b);
}

static void i2c_stop(sw_i2c_t *b)
{
    SDA_L(b); hd(b);
    scl_release(b); hd(b);
    SDA_H(b); hd(b);
}

static int i2c_wbyte(sw_i2c_t *b, uint8_t v)
{
    for (int i = 7; i >= 0; i--) {
        if (v & (1U << i)) { SDA_H(b); } else { SDA_L(b); }
        hd(b); scl_release(b); hd(b); SCL_L(b);
    }
    SDA_H(b); hd(b); scl_release(b); hd(b);
    const int ack = !SDA_IN(b);
    SCL_L(b); hd(b);
    if (!ack) b->nacks++;
    return ack ? 0 : -1;
}

static uint8_t i2c_rbyte(sw_i2c_t *b, int send_ack)
{
    uint8_t v = 0;
    SDA_H(b);
    for (int i = 0; i < 8; i++) {
        hd(b); scl_release(b); hd(b);
        v = (uint8_t)((v << 1) | (SDA_IN(b) ? 1U : 0U));
        SCL_L(b);
    }
    if (send_ack) { SDA_L(b); } else { SDA_H(b); }
    hd(b); scl_release(b); hd(b); SCL_L(b);
    SDA_H(b); hd(b);
    return v;
}

static void lock(sw_i2c_t *b)
{
    if (b->lock && xTaskGetSchedulerState() == taskSCHEDULER_RUNNING) xSemaphoreTake(b->lock, portMAX_DELAY);
}

static void unlock(sw_i2c_t *b)
{
    if (b->lock && xTaskGetSchedulerState() == taskSCHEDULER_RUNNING) xSemaphoreGive(b->lock);
}

void sw_i2c_init(sw_i2c_t *b)
{
    GPIO_InitTypeDef g = {0};
    g.Mode = GPIO_MODE_OUTPUT_OD;
    g.Pull = GPIO_PULLUP;
    g.Speed = GPIO_SPEED_FREQ_HIGH;
    SCL_H(b); SDA_H(b);
    g.Pin = b->scl_pin; HAL_GPIO_Init(b->scl_port, &g);
    g.Pin = b->sda_pin; HAL_GPIO_Init(b->sda_port, &g);
    /* bus recovery: clock out a slave stuck mid-byte, then STOP */
    for (int i = 0; i < 9 && !SDA_IN(b); i++) {
        SCL_L(b); hd(b); scl_release(b); hd(b);
    }
    i2c_stop(b);
    if (!b->lock) b->lock = xSemaphoreCreateMutex();
}

int sw_i2c_probe(sw_i2c_t *b, uint8_t addr7)
{
    lock(b);
    i2c_start(b);
    const int r = i2c_wbyte(b, (uint8_t)(addr7 << 1));
    i2c_stop(b);
    unlock(b);
    return r;
}

int sw_i2c_write(sw_i2c_t *b, uint8_t addr7, const uint8_t *data, size_t n)
{
    lock(b);
    i2c_start(b);
    int r = i2c_wbyte(b, (uint8_t)(addr7 << 1));
    for (size_t i = 0; r == 0 && i < n; i++) r = i2c_wbyte(b, data[i]);
    i2c_stop(b);
    unlock(b);
    return r;
}

int sw_i2c_read(sw_i2c_t *b, uint8_t addr7, uint8_t *data, size_t n)
{
    lock(b);
    i2c_start(b);
    const int r = i2c_wbyte(b, (uint8_t)((addr7 << 1) | 1U));
    if (r == 0) {
        for (size_t i = 0; i < n; i++) data[i] = i2c_rbyte(b, i + 1 < n);
    }
    i2c_stop(b);
    unlock(b);
    return r;
}

int sw_i2c_write_reg(sw_i2c_t *b, uint8_t addr7, uint8_t reg, uint8_t val)
{
    const uint8_t buf[2] = { reg, val };
    return sw_i2c_write(b, addr7, buf, 2);
}

int sw_i2c_read_regs(sw_i2c_t *b, uint8_t addr7, uint8_t reg, uint8_t *data, size_t n)
{
    lock(b);
    i2c_start(b);
    int r = i2c_wbyte(b, (uint8_t)(addr7 << 1));
    if (r == 0) r = i2c_wbyte(b, reg);
    if (r == 0) {
        i2c_start(b);                                   /* repeated START */
        r = i2c_wbyte(b, (uint8_t)((addr7 << 1) | 1U));
        if (r == 0) {
            for (size_t i = 0; i < n; i++) data[i] = i2c_rbyte(b, i + 1 < n);
        }
    }
    i2c_stop(b);
    unlock(b);
    return r;
}
