/*
 * lcd.h - 240x240 ST7789 on FSMC (8080 8-bit, Bank1 NE3, RS=A18).
 * FSMC timing and the panel init sequence are ported from the RT-Thread stm32f407-rt-spark BSP
 * board/ports/drv_lcd.c (Apache-2.0) to plain HAL; text rendering is our own.
 */
#ifndef LCD_DRV_H
#define LCD_DRV_H

#include <stdint.h>

#define LCD_W 240
#define LCD_H 240

/* RGB565 */
#define C_BLACK   0x0000
#define C_WHITE   0xFFFF
#define C_RED     0xF800
#define C_GREEN   0x07E0
#define C_DKGREEN 0x0320
#define C_BLUE    0x001F
#define C_NAVY    0x000F
#define C_AMBER   0xFD20
#define C_YELLOW  0xFFE0
#define C_GREY    0x8410
#define C_DKGREY  0x2104
#define C_CYAN    0x07FF

int  lcd_init(void);                         /* returns panel ID (0x81b3 for ST7789V3) */
void lcd_fill(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t color);
/* Draws ASCII text with the 5x7 font scaled by `scale` (cell = 6*scale x 8*scale px).
 * Char 0x7F renders a degree sign. Returns the x after the last glyph. */
uint16_t lcd_text(uint16_t x, uint16_t y, const char *s, uint8_t scale, uint16_t fg, uint16_t bg);
void lcd_backlight(int on);

#endif /* LCD_DRV_H */
