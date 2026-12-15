/*
 * sensor_task.c - SensorTask (prio PRIO_SENSOR, period SENSOR_PERIOD_MS = 100 ms, vTaskDelayUntil).
 *   every tick : ICM-20608 accel/gyro (motion + tilt)
 *   every 5    : AP3216C light / proximity
 *   every 20   : AHT21 trigger, fetched on the next tick (non-blocking 80 ms conversion)
 *   every 10   : 1 Hz summary -> MSG_SAMPLE to EventMgrTask
 * Measures its own period/jitter with the DWT cycle counter (FW-11).
 * A failed read is retried at the next scheduled read; after SENSOR_REINIT_AFTER consecutive failures
 * the sensor is re-initialised. Validity bits go with every sample, so EventMgr can raise a
 * fault and never reports a stale value as fine (FW-13).
 */
#include <math.h>
#include <stdlib.h>
#include "app.h"
#include "watchdog.h"
#include "app_config.h"
#include "board_pins.h"
#include "log.h"
#include "sensor_drv.h"
#include "soft_i2c.h"
#include "task.h"

static volatile bool s_rezero = true;
void sensor_request_rezero(void) { s_rezero = true; }

static const char *ackstr(int r) { return r == 0 ? "ACK" : "--"; }

static void probe_buses(void)
{
    LOGI("sens", "i2c probe: AHT@0x38 %s | AP3216C@0x1E %s | ICM@0x68 %s @0x69 %s | ES8388@0x10 %s @0x11 %s",
         ackstr(sw_i2c_probe(&g_i2c_aht, AHT_I2C_ADDR)), ackstr(sw_i2c_probe(&g_i2c_sbus, AP3216C_I2C_ADDR)),
         ackstr(sw_i2c_probe(&g_i2c_sbus, ICM20608_I2C_ADDR_LO)), ackstr(sw_i2c_probe(&g_i2c_sbus, ICM20608_I2C_ADDR_HI)),
         ackstr(sw_i2c_probe(&g_i2c_sbus, ES8388_I2C_ADDR_LO)), ackstr(sw_i2c_probe(&g_i2c_sbus, ES8388_I2C_ADDR_HI)));
}

static void SensorTask(void *arg)
{
    (void)arg;
    sw_i2c_init(&g_i2c_aht);
    sw_i2c_init(&g_i2c_sbus);
    probe_buses();
    bool aht_ok = aht_init() == 0, als_ok = ap3216c_init() == 0, imu_ok = icm_init() == 0;
    LOGI("sens", "init: aht=%d als=%d imu=%d", aht_ok, als_ok, imu_ok);

    uint8_t aht_fail = 0, als_fail = 0, imu_fail = 0;
    bool aht_valid = false, als_valid = false;
    float t_c = 0, rh = 0, lux = 0;
    uint16_t ps = 0, ir = 0;
    float ref[3] = { 0, 0, 1 }, rz[3] = { 0, 0, 0 };
    int rz_n = 0;
    float sum[3] = { 0, 0, 0 };
    int imu_n = 0;
    float gmax = 0;
    bool moved = false;
    uint32_t errors = 0, jit_max = 0, tick = 0;
    uint32_t last_cyc = dwt_cycles();
    TickType_t wake = xTaskGetTickCount();

    for (;;) {
        vTaskDelayUntil(&wake, pdMS_TO_TICKS(SENSOR_PERIOD_MS));
        wd_checkin(WD_SENSOR);
        const uint32_t cyc = dwt_cycles();
        const uint32_t period_us = (cyc - last_cyc) / (SystemCoreClock / 1000000U);
        last_cyc = cyc;
        if (tick > 2) {
            const uint32_t j = (uint32_t)abs((int32_t)period_us - (int32_t)(SENSOR_PERIOD_MS * 1000U));
            if (j > jit_max) jit_max = j;
        }
        tick++;

        /* ---- IMU (every tick) */
        imu_sample_t im;
        if (imu_ok && icm_read(&im) == 0) {
            imu_fail = 0;
            sum[0] += im.ax; sum[1] += im.ay; sum[2] += im.az; imu_n++;
            const float g = sqrtf(im.gx * im.gx + im.gy * im.gy + im.gz * im.gz);
            const float a = sqrtf(im.ax * im.ax + im.ay * im.ay + im.az * im.az);
            if (g > gmax) gmax = g;
            if (g > MOTION_GYRO_DPS || fabsf(a - 1.0f) > MOTION_ACC_G) moved = true;
            if (s_rezero) {
                rz[0] += im.ax; rz[1] += im.ay; rz[2] += im.az;
                if (++rz_n >= 10) {
                    const float n = sqrtf(rz[0] * rz[0] + rz[1] * rz[1] + rz[2] * rz[2]);
                    if (n > 0.5f) { ref[0] = rz[0] / n; ref[1] = rz[1] / n; ref[2] = rz[2] / n; }
                    rz[0] = rz[1] = rz[2] = 0; rz_n = 0;
                    s_rezero = false;
                    LOGI("sens", "tilt reference set (%d.%02d, %d.%02d, %d.%02d)",
                         (int)ref[0], abs((int)(ref[0] * 100) % 100), (int)ref[1], abs((int)(ref[1] * 100) % 100),
                         (int)ref[2], abs((int)(ref[2] * 100) % 100));
                }
            }
        } else {
            errors++;
            if (++imu_fail >= SENSOR_REINIT_AFTER * 10) { imu_ok = icm_init() == 0; imu_fail = 0; }
        }

        /* ---- AP3216C (every 500 ms) */
        if (tick % 5 == 0) {
            bool ps_ok = false;
            if (als_ok && ap3216c_read(&lux, &ps, &ir, &ps_ok) == 0) {
                als_valid = true; als_fail = 0;
            } else {
                als_valid = false; errors++;
                if (++als_fail >= SENSOR_REINIT_AFTER) { als_ok = ap3216c_init() == 0; als_fail = 0; }
            }
        }

        /* ---- AHT21 (trigger every 2 s, fetch 100 ms later) */
        if (tick % 20 == 0) {
            if (!aht_ok || aht_trigger() != 0) {
                aht_valid = false; errors++;
                if (++aht_fail >= SENSOR_REINIT_AFTER) { aht_ok = aht_init() == 0; aht_fail = 0; }
            }
        } else if (tick % 20 == 1 && aht_ok) {
            float t, h;
            const int r = aht_fetch(&t, &h);
            if (r == 0) { t_c = t; rh = h; aht_valid = true; aht_fail = 0; }
            else {
                aht_valid = false; errors++;
                if (++aht_fail >= SENSOR_REINIT_AFTER) { aht_ok = aht_init() == 0; aht_fail = 0; }
            }
        }

        /* ---- 1 Hz summary */
        if (tick % 10 == 0) {
            app_msg_t m = { .type = MSG_SAMPLE };
            sensor_data_t *s = &m.u.s;
            s->valid = (uint8_t)((aht_valid ? EL_VALID_AHT : 0) | (als_valid ? EL_VALID_ALS : 0) |
                                 (imu_n >= 5 ? EL_VALID_IMU : 0));
            s->t_c = t_c; s->rh = rh; s->lux = lux; s->prox = ps; s->ir = ir;
            if (imu_n > 0) {
                s->ax = sum[0] / imu_n; s->ay = sum[1] / imu_n; s->az = sum[2] / imu_n;
                const float n = sqrtf(s->ax * s->ax + s->ay * s->ay + s->az * s->az);
                float c = n > 0.1f ? (s->ax * ref[0] + s->ay * ref[1] + s->az * ref[2]) / n : 1.0f;
                if (c > 1.0f) c = 1.0f;
                if (c < -1.0f) c = -1.0f;
                s->tilt_deg = acosf(c) * 57.29578f;
            }
            s->gyro_max_dps = gmax;
            s->moved = moved ? 1u : 0u;
            app_post(&m);
            sum[0] = sum[1] = sum[2] = 0; imu_n = 0; gmax = 0; moved = false;

            app_lock();
            app_state_t *st = app_state_unsafe();
            st->sensor_err = errors;
            st->sensor_period_us = period_us;
            st->sensor_jitter_us_max = jit_max;
            app_unlock();
        }
    }
}

void sensor_task_start(void)
{
    if (xTaskCreate(SensorTask, "sensor", STACK_SENSOR, NULL, PRIO_SENSOR, NULL) != pdPASS) configASSERT(0);
}
