#ifndef ES8388_H
#define ES8388_H
#include <stdint.h>
/* Configure the ES8388 for recording (I2S slave, 16-bit). Returns 0 on success. */
int es8388_init_adc(uint8_t input_sel, uint8_t pga_gain);
#endif
