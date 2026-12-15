/*
 * lcd_st7789.c - ST7789 240x240 over FSMC (see lcd.h for attribution).
 */
#include "lcd.h"
#include "board_pins.h"
#include "stm32f4xx_hal.h"
#include "FreeRTOS.h"
#include "task.h"

#define LCD_REG (*(volatile uint8_t *)(LCD_FSMC_BASE))
#define LCD_RAM (*(volatile uint8_t *)(LCD_FSMC_BASE | LCD_FSMC_RS_OFFSET))

extern const uint8_t g_font5x7[96][5];

static SRAM_HandleTypeDef s_sram;

static void wr_cmd(uint8_t c) { LCD_REG = c; }
static void wr_dat(uint8_t d) { LCD_RAM = d; }

static void wr_seq(uint8_t cmd, const uint8_t *d, int n)
{
    wr_cmd(cmd);
    for (int i = 0; i < n; i++) wr_dat(d[i]);
}

/* FSMC pins: D0 PD14, D1 PD15, D2 PD0, D3 PD1, D4 PE7, D5 PE8, D6 PE9, D7 PE10,
 * NOE PD4, NWE PD5, A18 PD13, NE3 PG10 (all AF12) */
void HAL_SRAM_MspInit(SRAM_HandleTypeDef *h)
{
    (void)h;
    GPIO_InitTypeDef g = {0};
    __HAL_RCC_FSMC_CLK_ENABLE();
    g.Mode = GPIO_MODE_AF_PP;
    g.Pull = GPIO_NOPULL;
    g.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
    g.Alternate = GPIO_AF12_FSMC;
    g.Pin = GPIO_PIN_0 | GPIO_PIN_1 | GPIO_PIN_4 | GPIO_PIN_5 | GPIO_PIN_13 | GPIO_PIN_14 | GPIO_PIN_15;
    HAL_GPIO_Init(GPIOD, &g);
    g.Pin = GPIO_PIN_7 | GPIO_PIN_8 | GPIO_PIN_9 | GPIO_PIN_10;
    HAL_GPIO_Init(GPIOE, &g);
    g.Pin = GPIO_PIN_10;
    HAL_GPIO_Init(GPIOG, &g);
}

void lcd_backlight(int on)
{
    HAL_GPIO_WritePin(LCD_BL_PORT, LCD_BL_PIN, on ? GPIO_PIN_SET : GPIO_PIN_RESET);
}

static void set_window(uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2)
{
    const uint8_t xa[4] = { (uint8_t)(x1 >> 8), (uint8_t)x1, (uint8_t)(x2 >> 8), (uint8_t)x2 };
    const uint8_t ya[4] = { (uint8_t)(y1 >> 8), (uint8_t)y1, (uint8_t)(y2 >> 8), (uint8_t)y2 };
    wr_seq(0x2A, xa, 4);
    wr_seq(0x2B, ya, 4);
    wr_cmd(0x2C);
}

int lcd_init(void)
{
    GPIO_InitTypeDef g = {0};
    g.Mode = GPIO_MODE_OUTPUT_PP;
    g.Speed = GPIO_SPEED_FREQ_LOW;
    g.Pin = LCD_RST_PIN; HAL_GPIO_Init(LCD_RST_PORT, &g);
    g.Pin = LCD_BL_PIN;  HAL_GPIO_Init(LCD_BL_PORT, &g);
    lcd_backlight(0);

    HAL_GPIO_WritePin(LCD_RST_PORT, LCD_RST_PIN, GPIO_PIN_RESET);
    vTaskDelay(pdMS_TO_TICKS(50));
    HAL_GPIO_WritePin(LCD_RST_PORT, LCD_RST_PIN, GPIO_PIN_SET);
    vTaskDelay(pdMS_TO_TICKS(120));

    FSMC_NORSRAM_TimingTypeDef rt = {0}, wt = {0};
    s_sram.Instance = FSMC_NORSRAM_DEVICE;
    s_sram.Extended = FSMC_NORSRAM_EXTENDED_DEVICE;
    s_sram.Init.NSBank = FSMC_NORSRAM_BANK3;
    s_sram.Init.DataAddressMux = FSMC_DATA_ADDRESS_MUX_DISABLE;
    s_sram.Init.MemoryType = FSMC_MEMORY_TYPE_SRAM;
    s_sram.Init.MemoryDataWidth = FSMC_NORSRAM_MEM_BUS_WIDTH_8;
    s_sram.Init.BurstAccessMode = FSMC_BURST_ACCESS_MODE_DISABLE;
    s_sram.Init.WaitSignalPolarity = FSMC_WAIT_SIGNAL_POLARITY_LOW;
    s_sram.Init.WrapMode = FSMC_WRAP_MODE_DISABLE;
    s_sram.Init.WaitSignalActive = FSMC_WAIT_TIMING_BEFORE_WS;
    s_sram.Init.WriteOperation = FSMC_WRITE_OPERATION_ENABLE;
    s_sram.Init.WaitSignal = FSMC_WAIT_SIGNAL_DISABLE;
    s_sram.Init.ExtendedMode = FSMC_EXTENDED_MODE_ENABLE;
    s_sram.Init.AsynchronousWait = FSMC_ASYNCHRONOUS_WAIT_DISABLE;
    s_sram.Init.WriteBurst = FSMC_WRITE_BURST_DISABLE;
    s_sram.Init.PageSize = FSMC_PAGE_SIZE_NONE;
    rt.AddressSetupTime = 15; rt.DataSetupTime = 60; rt.AccessMode = FSMC_ACCESS_MODE_A;
    wt.AddressSetupTime = 9;  wt.DataSetupTime = 8;  wt.AccessMode = FSMC_ACCESS_MODE_A;
    if (HAL_SRAM_Init(&s_sram, &rt, &wt) != HAL_OK) return -1;
    vTaskDelay(pdMS_TO_TICKS(20));

    wr_cmd(0x04);                                   /* read display ID */
    (void)LCD_RAM;                                  /* dummy */
    uint16_t id = LCD_RAM;
    id = LCD_RAM;
    id = (uint16_t)((id << 8) | LCD_RAM);

    static const uint8_t b2[] = { 0x0C, 0x0C, 0x00, 0x33, 0x33 };
    static const uint8_t e0[] = { 0xD0, 0x04, 0x0D, 0x11, 0x13, 0x2B, 0x3F, 0x54, 0x4C, 0x18, 0x0D, 0x0B, 0x1F, 0x23 };
    static const uint8_t e1[] = { 0xD0, 0x04, 0x0C, 0x11, 0x13, 0x2C, 0x3F, 0x44, 0x51, 0x2F, 0x1F, 0x1F, 0x20, 0x23 };
    static const uint8_t d0[] = { 0xA4, 0xA1 };
    wr_seq(0x36, (const uint8_t[]){ 0x00 }, 1);     /* MADCTL */
    wr_seq(0x3A, (const uint8_t[]){ 0x65 }, 1);     /* RGB565 */
    wr_seq(0xB2, b2, sizeof b2);                    /* porch */
    wr_seq(0xB7, (const uint8_t[]){ 0x35 }, 1);
    wr_seq(0xBB, (const uint8_t[]){ 0x37 }, 1);
    wr_seq(0xC0, (const uint8_t[]){ 0x2C }, 1);
    wr_seq(0xC2, (const uint8_t[]){ 0x01 }, 1);
    wr_seq(0xC3, (const uint8_t[]){ 0x12 }, 1);
    wr_seq(0xC4, (const uint8_t[]){ 0x20 }, 1);
    wr_seq(0xC6, (const uint8_t[]){ 0x0F }, 1);
    wr_seq(0xD0, d0, sizeof d0);
    wr_seq(0xE0, e0, sizeof e0);
    wr_seq(0xE1, e1, sizeof e1);
    wr_cmd(0x21);                                   /* inversion on (panel is IPS) */
    wr_seq(0x35, (const uint8_t[]){ 0x00 }, 1);     /* TE on */
    wr_cmd(0x11);                                   /* sleep out */
    vTaskDelay(pdMS_TO_TICKS(120));
    wr_cmd(0x29);                                   /* display on */
    lcd_fill(0, 0, LCD_W, LCD_H, C_BLACK);
    lcd_backlight(1);
    return id;
}

void lcd_fill(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t color)
{
    if (!w || !h || x >= LCD_W || y >= LCD_H) return;
    if (x + w > LCD_W) w = (uint16_t)(LCD_W - x);
    if (y + h > LCD_H) h = (uint16_t)(LCD_H - y);
    set_window(x, y, (uint16_t)(x + w - 1), (uint16_t)(y + h - 1));
    const uint8_t hi = (uint8_t)(color >> 8), lo = (uint8_t)color;
    for (uint32_t n = (uint32_t)w * h; n; n--) { LCD_RAM = hi; LCD_RAM = lo; }
}

uint16_t lcd_text(uint16_t x, uint16_t y, const char *s, uint8_t scale, uint16_t fg, uint16_t bg)
{
    const uint8_t fh = (uint8_t)(fg >> 8), fl = (uint8_t)fg, bh = (uint8_t)(bg >> 8), bl = (uint8_t)bg;
    const uint16_t cw = (uint16_t)(6 * scale), ch = (uint16_t)(8 * scale);
    for (; *s; s++) {
        if (x + cw > LCD_W) break;
        uint8_t c = (uint8_t)*s;
        if (c < 32 || c > 127) c = '?';
        const uint8_t *glyph = g_font5x7[c - 32];
        set_window(x, y, (uint16_t)(x + cw - 1), (uint16_t)(y + ch - 1));
        for (uint16_t py = 0; py < ch; py++) {
            const uint8_t row = (uint8_t)(py / scale);
            for (uint16_t px = 0; px < cw; px++) {
                const uint8_t col = (uint8_t)(px / scale);
                const int on = col < 5 && row < 7 && (glyph[col] >> row) & 1U;
                LCD_RAM = on ? fh : bh;
                LCD_RAM = on ? fl : bl;
            }
        }
        x = (uint16_t)(x + cw);
    }
    return x;
}
