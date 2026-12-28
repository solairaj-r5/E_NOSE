#ifndef BOARD_CONFIG_H
#define BOARD_CONFIG_H

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/spi_master.h"
#include "esp_adc/adc_oneshot.h"

/* ================= BOARD INFORMATION ================= */

#define BOARD_NAME "Waveshare ESP32-S3 1.46 Round Display"

#define BOARD_FLASH_SIZE_MB 16
#define BOARD_PSRAM_SIZE_MB 8

/* ================= I2C CONFIGURATION ================= */

#define BOARD_I2C_PORT          I2C_NUM_0
#define BOARD_I2C_SDA           GPIO_NUM_11
#define BOARD_I2C_SCL           GPIO_NUM_10
#define BOARD_I2C_GLITCH_COUNT  7
#define BOARD_I2C_PULLUP        1

/* ================= LCD QSPI CONFIGURATION ================= */

#define BOARD_LCD_SPI_HOST SPI2_HOST

#define BOARD_LCD_CLK GPIO_NUM_40
#define BOARD_LCD_D0  GPIO_NUM_46
#define BOARD_LCD_D1  GPIO_NUM_45
#define BOARD_LCD_D2  GPIO_NUM_42
#define BOARD_LCD_D3  GPIO_NUM_41
#define BOARD_LCD_CS  GPIO_NUM_21

/* ================= LCD BACKLIGHT ================= */

#define BOARD_LCD_BL     GPIO_NUM_5
#define BOARD_LCD_BL_ON  1
#define BOARD_LCD_BL_OFF 0

/* ================= DISPLAY SPECIFICATIONS ================= */

#define BOARD_LCD_H_RES        412
#define BOARD_LCD_V_RES        412
#define BOARD_LCD_BPP          16
#define BOARD_LCD_BUFFER_LINES 40

#define BOARD_LCD_RESET_GPIO GPIO_NUM_NC

/* ================= TCA9554 IO EXPANDER ================= */

#define BOARD_EXPANDER_ADDR       0x20
#define BOARD_EXPANDER_SPEED      400000
#define BOARD_EXPANDER_REG_OUTPUT 0x01
#define BOARD_EXPANDER_REG_CONFIG 0x03

#define BOARD_TOUCH_RESET_BIT (1U << 1)
#define BOARD_LCD_RESET_BIT   (1U << 2)

/* ================= TOUCHSCREEN CONFIGURATION ================= */

#define BOARD_TOUCH_I2C_ADDR 0x53

#define BOARD_TOUCH_RST_GPIO GPIO_NUM_NC
#define BOARD_TOUCH_INT_GPIO GPIO_NUM_NC

#define BOARD_TOUCH_SWAP_XY  0
#define BOARD_TOUCH_MIRROR_X 0
#define BOARD_TOUCH_MIRROR_Y 0

/* ================= LVGL CONFIGURATION ================= */

#define BOARD_LVGL_TICK_MS 2

/* ================= SENSOR GPIO & ADC ALLOCATION ================= */

/* DHT11 Single-Wire Digital GPIO (Header Pin 13) */
#define BOARD_DHT11_GPIO        GPIO_NUM_13

/* ENS160 I2C Addresses (0x52 when ADDR=LOW, 0x53 conflicts with Touch) */
#define BOARD_ENS160_ADDR_PRIMARY   0x52
#define BOARD_ENS160_ADDR_SECONDARY 0x53

/* MQ135 Analog Input (Header Pin 1 -> GPIO1 -> ADC1_CH0) */
#define BOARD_MQ135_GPIO        GPIO_NUM_1
#define BOARD_MQ135_ADC_UNIT    ADC_UNIT_1
#define BOARD_MQ135_ADC_CHANNEL ADC_CHANNEL_0

/* MQ4 Analog Input (Header Pin 3 -> GPIO3 -> ADC1_CH2) */
#define BOARD_MQ4_GPIO          GPIO_NUM_3
#define BOARD_MQ4_ADC_UNIT      ADC_UNIT_1
#define BOARD_MQ4_ADC_CHANNEL   ADC_CHANNEL_2

/* Soil Moisture Analog Input (Header Pin 12 -> GPIO12 -> ADC2_CH1) */
#define BOARD_SOIL_GPIO         GPIO_NUM_12
#define BOARD_SOIL_ADC_UNIT     ADC_UNIT_2
#define BOARD_SOIL_ADC_CHANNEL  ADC_CHANNEL_1

/* Voltage Divider Scaling for 5V MQ Sensors (10k top + 20k bottom -> 1.5x) */
#define BOARD_MQ_DIVIDER_RATIO  1.5f

#endif
