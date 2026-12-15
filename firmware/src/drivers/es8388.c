/*
 * es8388.c - ES8388 codec, ADC (record) path only, I2S slave, 16-bit Philips, MCLK = 256 fs.
 * Register values follow the RT-Spark BSP board/ports/audio/drv_es8388.c (Apache-2.0) and the
 * Everest ES8388 datasheet. Written for HAL + our soft-I2C (shared sensor bus, mutex-protected).
 */
#include "es8388.h"
#include "board_pins.h"
#include "soft_i2c.h"
#include "log.h"
#include "FreeRTOS.h"
#include "task.h"

#define R_CONTROL1   0x00
#define R_CONTROL2   0x01
#define R_CHIPPOWER  0x02
#define R_ADCPOWER   0x03
#define R_DACPOWER   0x04
#define R_MASTERMODE 0x08
#define R_ADCCTRL1   0x09   /* PGA gain L/R (3 dB steps) */
#define R_ADCCTRL2   0x0A   /* input select */
#define R_ADCCTRL3   0x0B
#define R_ADCCTRL4   0x0C   /* format */
#define R_ADCCTRL5   0x0D   /* fs ratio */
#define R_ADCCTRL8   0x10   /* L ADC digital volume */
#define R_ADCCTRL9   0x11   /* R ADC digital volume */
#define R_DACCTRL3   0x19
#define R_DACCTRL21  0x2B

static int wr(uint8_t r, uint8_t v) { return sw_i2c_write_reg(&g_i2c_sbus, ES8388_I2C_ADDR_LO, r, v); }

int es8388_init_adc(uint8_t input_sel, uint8_t pga_gain)
{
    int e = 0;
    /* Soft reset first. An MCU reset (watchdog, flashing, NRST) does not power-cycle the codec, and without this
     * the ES8388 came back from an IWDG reset with the ADC at ~-8 dBFS of noise (L rms 16937 vs ~760 cold). */
    e |= wr(R_CONTROL1, 0x80);      /* SCPReset: control-port registers to defaults */
    vTaskDelay(pdMS_TO_TICKS(2));
    e |= wr(R_CONTROL1, 0x00);
    vTaskDelay(pdMS_TO_TICKS(2));
    e |= wr(R_DACCTRL3, 0x04);      /* DAC muted */
    e |= wr(R_CONTROL2, 0x50);
    e |= wr(R_CHIPPOWER, 0x00);
    e |= wr(R_MASTERMODE, 0x00);    /* codec is I2S SLAVE: STM32 I2S3 generates MCLK/BCLK/LRCK */
    e |= wr(R_DACPOWER, 0xC0);      /* DAC + outputs off (record only) */
    e |= wr(R_CONTROL1, 0x12);
    e |= wr(R_DACCTRL21, 0x80);     /* ADC and DAC share one LRCK */
    e |= wr(R_ADCPOWER, 0xFF);      /* power ADC down while configuring */
    e |= wr(R_ADCCTRL1, pga_gain);  /* e.g. 0x88 = +24 dB both channels */
    e |= wr(R_ADCCTRL2, input_sel); /* BSP: 0x10 = onboard mic, 0x50 = headset mic */
    e |= wr(R_ADCCTRL3, 0x02);
    e |= wr(R_ADCCTRL4, 0x0C);      /* 16-bit, I2S (Philips) */
    e |= wr(R_ADCCTRL5, 0x02);      /* single speed, MCLK/LRCK = 256 */
    e |= wr(R_ADCCTRL8, 0x00);      /* 0 dB digital volume */
    e |= wr(R_ADCCTRL9, 0x00);
    e |= wr(R_CHIPPOWER, 0xF0);     /* restart the internal state machine */
    vTaskDelay(pdMS_TO_TICKS(5));
    e |= wr(R_CHIPPOWER, 0x00);
    e |= wr(R_ADCPOWER, 0x00);      /* ADC L/R, inputs and MIC bias on */
    LOGI("codec", "ES8388 ADC init %s (input 0x%02x, PGA 0x%02x)", e ? "FAILED" : "ok", input_sel, pga_gain);
    return e ? -1 : 0;
}
