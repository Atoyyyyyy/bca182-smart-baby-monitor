/*
 * sensor_drv.h - onboard sensor drivers (HAL GPIO + soft I2C, FreeRTOS delays).
 * Register maps from the vendor datasheets: Aosong AHT20/AHT21, LITE-ON AP3216C,
 * TDK InvenSense ICM-20608-G. Init/convert logic mirrors the RT-Thread packages
 * aht10 / ap3216c / icm20608 (Apache-2.0), which were used as a pin and sequence reference.
 */
#ifndef SENSOR_DRV_H
#define SENSOR_DRV_H

#include <stdbool.h>
#include <stdint.h>

/* ---- AHT21 (AHT10 compatible) temperature / humidity ---- */
int  aht_init(void);                                /* 0 ok */
int  aht_read(float *t_c, float *rh);               /* blocking ~80 ms (vTaskDelay); 0 ok */
int  aht_trigger(void);                             /* start a conversion (non-blocking) */
int  aht_fetch(float *t_c, float *rh);              /* read result >= 80 ms after trigger; 0 ok */
bool aht_has_crc(void);

/* ---- AP3216C ambient light + proximity + IR ---- */
int  ap3216c_init(void);
int  ap3216c_read(float *lux, uint16_t *ps, uint16_t *ir, bool *ps_valid);

/* ---- ICM-20608 6-axis IMU ---- */
typedef struct { float ax, ay, az; float gx, gy, gz; float temp_c; } imu_sample_t;
int  icm_init(void);                                /* probes 0x68/0x69 + WHO_AM_I */
int  icm_read(imu_sample_t *s);
uint8_t icm_whoami(void);

#endif /* SENSOR_DRV_H */
