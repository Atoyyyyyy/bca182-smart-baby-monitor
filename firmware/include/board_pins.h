/*
 * board_pins.h — RT-Thread RT-Spark (Spark-1) pin map.
 *
 * Pin knowledge derived from the RT-Thread BSP (Apache-2.0):
 *   https://github.com/RT-Thread/rt-thread/tree/master/bsp/stm32/stm32f407-rt-spark
 *   (board/Kconfig, board/CubeMX_Config/CubeMX_Config.ioc, board/ports/)
 * Only pin/wiring facts were taken; all drivers here are written for STM32Cube HAL.
 * Items marked VERIFY must be confirmed against the physical board / schematic.
 */
#ifndef BOARD_PINS_H
#define BOARD_PINS_H

#include "stm32f4xx_hal.h"

/* ---- Console: USART1 -> ST-LINK V2-1 Virtual COM Port (COM3 on dev PC) ---- */
#define CONSOLE_UART            USART1
#define CONSOLE_TX_PORT         GPIOA
#define CONSOLE_TX_PIN          GPIO_PIN_9
#define CONSOLE_RX_PORT         GPIOA
#define CONSOLE_RX_PIN          GPIO_PIN_10
#define CONSOLE_AF              GPIO_AF7_USART1
#define CONSOLE_BAUD            115200U

/* ---- Status LED: one bi-colour package, active-LOW (verified M0: R+G = yellow) ---- */
#define LED_R_PORT              GPIOF
#define LED_R_PIN               GPIO_PIN_12
#define LED_B_PORT              GPIOF         /* BSP calls it LED_B; it is the GREEN die */
#define LED_B_PIN               GPIO_PIN_11
#define LED_G_PORT              LED_B_PORT
#define LED_G_PIN               LED_B_PIN
#define LED_ON                  GPIO_PIN_RESET
#define LED_OFF                 GPIO_PIN_SET

/* ---- Keys (VERIFY pull/active level) ---- */
#define KEY_UP_PORT             GPIOC   /* also wake-up */
#define KEY_UP_PIN              GPIO_PIN_5
#define KEY_DOWN_PORT           GPIOC
#define KEY_DOWN_PIN            GPIO_PIN_1
#define KEY_LEFT_PORT           GPIOC
#define KEY_LEFT_PIN            GPIO_PIN_0
#define KEY_RIGHT_PORT          GPIOC
#define KEY_RIGHT_PIN           GPIO_PIN_4

/* ---- AHT21 temperature/humidity (bit-banged I2C "bus 3") ---- */
#define AHT_SCL_PORT            GPIOE
#define AHT_SCL_PIN             GPIO_PIN_0
#define AHT_SDA_PORT            GPIOE
#define AHT_SDA_PIN             GPIO_PIN_1
#define AHT_I2C_ADDR            0x38U

/* ---- Shared sensor/codec I2C "bus 2": AP3216C, ICM20608, ES8388 (PF0/PF1 = HW I2C2 pins) ---- */
#define SBUS_SCL_PORT           GPIOF
#define SBUS_SCL_PIN            GPIO_PIN_1
#define SBUS_SDA_PORT           GPIOF
#define SBUS_SDA_PIN            GPIO_PIN_0
#define AP3216C_I2C_ADDR        0x1EU
#define ICM20608_I2C_ADDR_LO    0x68U
#define ICM20608_I2C_ADDR_HI    0x69U
#define ES8388_I2C_ADDR_LO      0x10U
#define ES8388_I2C_ADDR_HI      0x11U

/* ---- RW007 Wi-Fi on SPI2 (shared with SPI flash) ---- */
#define WIFI_SPI                SPI2
#define WIFI_SCK_PORT           GPIOB
#define WIFI_SCK_PIN            GPIO_PIN_13   /* also RW007 BOOT0 strap at reset */
#define WIFI_MISO_PORT          GPIOC
#define WIFI_MISO_PIN           GPIO_PIN_2
#define WIFI_MOSI_PORT          GPIOC
#define WIFI_MOSI_PIN           GPIO_PIN_3
#define WIFI_CS_PORT            GPIOF
#define WIFI_CS_PIN             GPIO_PIN_10   /* also RW007 BOOT1 strap at reset */
#define WIFI_INT_PORT           GPIOG
#define WIFI_INT_PIN            GPIO_PIN_11   /* INT/BUSY */
#define WIFI_RST_PORT           GPIOG
#define WIFI_RST_PIN            GPIO_PIN_15

/* ---- LCD 240x240 (ST7789-class) on FSMC 8080 8-bit, Bank1 NE3, RS = A18 ---- */
#define LCD_RST_PORT            GPIOD
#define LCD_RST_PIN             GPIO_PIN_3
#define LCD_BL_PORT             GPIOF
#define LCD_BL_PIN              GPIO_PIN_9    /* TIM14_CH1 PWM capable */
#define LCD_FSMC_BASE           0x68000000UL  /* Bank1 sub-bank 3 (NE3) */
#define LCD_FSMC_RS_OFFSET      (1UL << 18)   /* A18 high = data, low = command (8-bit bus) */

/* ---- WS2812B RGB matrix (19 LEDs) ---- */
#define MATRIX_DIN_PORT         GPIOA
#define MATRIX_DIN_PIN          GPIO_PIN_7    /* TIM3_CH2 */
#define MATRIX_EN_PORT          GPIOF
#define MATRIX_EN_PIN           GPIO_PIN_2

/* ---- Audio codec ES8388 on I2S3 full duplex (STM32 = master). Derived from the F407 AF map:
 * PC10-12 belong to SDIO and PA4 to the DAC, so I2S3 must use PB3/PA15/PB5 (+PB4 ext, PC7 MCK). VERIFY on board. */
#define I2S3_CK_PIN             GPIO_PIN_3    /* PB3  AF6 */
#define I2S3_SD_PIN             GPIO_PIN_5    /* PB5  AF6 (to codec DAC, unused) */
#define I2S3_EXTSD_PIN          GPIO_PIN_4    /* PB4  AF7 I2S3ext_SD (from codec ADC) */
#define I2S3_WS_PORT            GPIOA
#define I2S3_WS_PIN             GPIO_PIN_15   /* PA15 AF6 */
#define I2S3_MCK_PORT           GPIOC
#define I2S3_MCK_PIN            GPIO_PIN_7    /* PC7  AF6 */

/* ---- Buzzer: PB0 (TIM3_CH3, AF2), driven high = sound. VERIFY: boot chirp must be audible ---- */
#define BUZZER_PORT             GPIOB
#define BUZZER_PIN              GPIO_PIN_0
#define BUZZER_AF               GPIO_AF2_TIM3
#define BUZZER_TIM              TIM3
#define BUZZER_IDLE             GPIO_PIN_RESET

#endif /* BOARD_PINS_H */
