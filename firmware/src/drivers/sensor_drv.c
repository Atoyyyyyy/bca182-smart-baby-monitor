/*
 * sensor_drv.c - AHT21, AP3216C, ICM-20608 drivers on soft I2C.
 * Sequences follow the vendor datasheets; the RT-Thread aht10/ap3216c/icm20608 packages
 * (Apache-2.0) served as a cross-check of register usage. No RT-Thread code is linked.
 */
#include "sensor_drv.h"
#include "board_pins.h"
#include "soft_i2c.h"
#include "log.h"
#include "FreeRTOS.h"
#include "task.h"

/* ============================================================ AHT21 */
#define AHT_CMD_INIT20   0xBE   /* AHT20/21 calibrate */
#define AHT_CMD_INIT10   0xE1   /* AHT10 calibrate */
#define AHT_CMD_MEASURE  0xAC
#define AHT_ST_BUSY      0x80
#define AHT_ST_CAL       0x08

static int8_t s_aht_crc = -1;   /* -1 unknown, 1 CRC byte present (AHT2x), 0 none (AHT10) */

static uint8_t crc8_31(const uint8_t *d, int n)
{
    uint8_t c = 0xFF;
    for (int i = 0; i < n; i++) {
        c ^= d[i];
        for (int b = 0; b < 8; b++) c = (c & 0x80) ? (uint8_t)((c << 1) ^ 0x31) : (uint8_t)(c << 1);
    }
    return c;
}

bool aht_has_crc(void) { return s_aht_crc == 1; }

int aht_init(void)
{
    uint8_t st = 0;
    vTaskDelay(pdMS_TO_TICKS(40));                        /* power-on time */
    if (sw_i2c_read(&g_i2c_aht, AHT_I2C_ADDR, &st, 1) != 0) return -1;
    if (!(st & AHT_ST_CAL)) {
        const uint8_t c20[3] = { AHT_CMD_INIT20, 0x08, 0x00 };
        if (sw_i2c_write(&g_i2c_aht, AHT_I2C_ADDR, c20, 3) != 0) {
            const uint8_t c10[3] = { AHT_CMD_INIT10, 0x08, 0x00 };
            if (sw_i2c_write(&g_i2c_aht, AHT_I2C_ADDR, c10, 3) != 0) return -1;
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    LOGI("aht", "status 0x%02x (calibrated=%d)", st, (st & AHT_ST_CAL) ? 1 : 0);
    return 0;
}

int aht_trigger(void)
{
    const uint8_t cmd[3] = { AHT_CMD_MEASURE, 0x33, 0x00 };
    return sw_i2c_write(&g_i2c_aht, AHT_I2C_ADDR, cmd, 3) != 0 ? -1 : 0;
}

int aht_read(float *t_c, float *rh)
{
    if (aht_trigger() != 0) return -1;
    vTaskDelay(pdMS_TO_TICKS(80));
    return aht_fetch(t_c, rh);
}

int aht_fetch(float *t_c, float *rh)
{
    uint8_t b[7] = {0};
    for (int tries = 0; tries < 3; tries++) {
        if (sw_i2c_read(&g_i2c_aht, AHT_I2C_ADDR, b, 7) != 0) return -1;
        if (!(b[0] & AHT_ST_BUSY)) break;
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    if (b[0] & AHT_ST_BUSY) return -2;
    const bool crc_ok = crc8_31(b, 6) == b[6];
    if (s_aht_crc < 0) {
        s_aht_crc = crc_ok ? 1 : 0;
        LOGI("aht", "sensor type: %s", crc_ok ? "AHT2x (CRC)" : "AHT10-style (no CRC byte)");
    } else if (s_aht_crc == 1 && !crc_ok) {
        return -3;                                         /* corrupted transfer: caller retries */
    }
    const uint32_t hraw = ((uint32_t)b[1] << 12) | ((uint32_t)b[2] << 4) | (b[3] >> 4);
    const uint32_t traw = (((uint32_t)b[3] & 0x0F) << 16) | ((uint32_t)b[4] << 8) | b[5];
    *rh  = (float)hraw * 100.0f / 1048576.0f;
    *t_c = (float)traw * 200.0f / 1048576.0f - 50.0f;
    if (*t_c < -40.0f || *t_c > 85.0f || *rh < 0.0f || *rh > 100.0f) return -4;
    return 0;
}

/* ============================================================ AP3216C */
#define AP_REG_SYS     0x00
#define AP_SYS_ALS_PS_IR 0x03
#define AP_SYS_RESET   0x04
#define AP_REG_IR_L    0x0A

int ap3216c_init(void)
{
    if (sw_i2c_write_reg(&g_i2c_sbus, AP3216C_I2C_ADDR, AP_REG_SYS, AP_SYS_RESET) != 0) return -1;
    vTaskDelay(pdMS_TO_TICKS(15));
    if (sw_i2c_write_reg(&g_i2c_sbus, AP3216C_I2C_ADDR, AP_REG_SYS, AP_SYS_ALS_PS_IR) != 0) return -1;
    vTaskDelay(pdMS_TO_TICKS(120));                       /* first ALS conversion ~100 ms */
    return 0;
}

int ap3216c_read(float *lux, uint16_t *ps, uint16_t *ir, bool *ps_valid)
{
    uint8_t r[6];
    for (uint8_t i = 0; i < 6; i++) {                     /* byte-wise reads (no auto-increment assumed) */
        if (sw_i2c_read_regs(&g_i2c_sbus, AP3216C_I2C_ADDR, (uint8_t)(AP_REG_IR_L + i), &r[i], 1) != 0) return -1;
    }
    *ir = (uint16_t)(((uint16_t)r[1] << 2) | (r[0] & 0x03));
    const uint16_t als = (uint16_t)(((uint16_t)r[3] << 8) | r[2]);
    *lux = (float)als * 0.35f;                            /* default range 20661 lux -> 0.35 lux/count */
    *ps = (uint16_t)((((uint16_t)r[5] & 0x3F) << 4) | (r[4] & 0x0F));
    *ps_valid = !(r[4] & 0x40);                           /* IR overflow makes PS invalid */
    return 0;
}

/* ============================================================ ICM-20608 */
#define ICM_SMPLRT_DIV   0x19
#define ICM_CONFIG       0x1A
#define ICM_GYRO_CONFIG  0x1B
#define ICM_ACCEL_CONFIG 0x1C
#define ICM_ACCEL_CONFIG2 0x1D
#define ICM_ACCEL_XOUT_H 0x3B
#define ICM_PWR_MGMT_1   0x6B
#define ICM_PWR_MGMT_2   0x6C
#define ICM_WHO_AM_I     0x75

static uint8_t s_icm_addr;
static uint8_t s_icm_id;

uint8_t icm_whoami(void) { return s_icm_id; }

int icm_init(void)
{
    const uint8_t cand[2] = { ICM20608_I2C_ADDR_LO, ICM20608_I2C_ADDR_HI };
    s_icm_addr = 0;
    for (int i = 0; i < 2 && !s_icm_addr; i++) {
        uint8_t id = 0;
        if (sw_i2c_read_regs(&g_i2c_sbus, cand[i], ICM_WHO_AM_I, &id, 1) == 0 && id != 0x00 && id != 0xFF) {
            s_icm_addr = cand[i];
            s_icm_id = id;
        }
    }
    if (!s_icm_addr) return -1;
    LOGI("imu", "ICM-20608 at 0x%02x WHO_AM_I=0x%02x (expect 0xAF G / 0xAE D)", s_icm_addr, s_icm_id);
    sw_i2c_write_reg(&g_i2c_sbus, s_icm_addr, ICM_PWR_MGMT_1, 0x80);      /* reset */
    vTaskDelay(pdMS_TO_TICKS(100));
    int r = 0;
    r |= sw_i2c_write_reg(&g_i2c_sbus, s_icm_addr, ICM_PWR_MGMT_1, 0x01);  /* auto clock */
    vTaskDelay(pdMS_TO_TICKS(10));
    r |= sw_i2c_write_reg(&g_i2c_sbus, s_icm_addr, ICM_SMPLRT_DIV, 0x07);
    r |= sw_i2c_write_reg(&g_i2c_sbus, s_icm_addr, ICM_CONFIG, 0x04);      /* gyro DLPF 20 Hz */
    r |= sw_i2c_write_reg(&g_i2c_sbus, s_icm_addr, ICM_GYRO_CONFIG, 0x18); /* +-2000 dps */
    r |= sw_i2c_write_reg(&g_i2c_sbus, s_icm_addr, ICM_ACCEL_CONFIG, 0x00);/* +-2 g */
    r |= sw_i2c_write_reg(&g_i2c_sbus, s_icm_addr, ICM_ACCEL_CONFIG2, 0x04);/* accel DLPF 21 Hz */
    r |= sw_i2c_write_reg(&g_i2c_sbus, s_icm_addr, ICM_PWR_MGMT_2, 0x00);  /* all axes on */
    return r ? -1 : 0;
}

int icm_read(imu_sample_t *s)
{
    uint8_t b[14];
    if (!s_icm_addr) return -1;
    if (sw_i2c_read_regs(&g_i2c_sbus, s_icm_addr, ICM_ACCEL_XOUT_H, b, sizeof b) != 0) return -1;
    int16_t v[7];
    for (int i = 0; i < 7; i++) v[i] = (int16_t)(((uint16_t)b[2 * i] << 8) | b[2 * i + 1]);
    s->ax = v[0] / 16384.0f; s->ay = v[1] / 16384.0f; s->az = v[2] / 16384.0f;
    s->temp_c = v[3] / 326.8f + 25.0f;
    s->gx = v[4] / 16.4f; s->gy = v[5] / 16.4f; s->gz = v[6] / 16.4f;
    if (s->ax == 0.0f && s->ay == 0.0f && s->az == 0.0f) return -2;   /* all-zero = not running */
    return 0;
}
