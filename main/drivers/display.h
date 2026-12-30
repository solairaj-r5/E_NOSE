#ifndef DISPLAY_H
#define DISPLAY_H

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

/*
 * RGB565 colour definitions.
 */

#define DISPLAY_COLOR_BLACK    0x0000
#define DISPLAY_COLOR_WHITE    0xFFFF
#define DISPLAY_COLOR_RED      0xF800
#define DISPLAY_COLOR_GREEN    0x07E0
#define DISPLAY_COLOR_BLUE     0x001F
#define DISPLAY_COLOR_YELLOW   0xFFE0
#define DISPLAY_COLOR_CYAN     0x07FF
#define DISPLAY_COLOR_MAGENTA  0xF81F

/*
 * Initialize the LCD hardware.
 */

esp_err_t display_init(void);

/*
 * Check display initialization status.
 */

bool display_is_initialized(void);
bool display_is_backlight_initialized(void);

/*
 * Enable or disable the LCD backlight.
 */

esp_err_t display_set_backlight(bool enable);

/*
 * Return display resolution.
 */

uint16_t display_get_width(void);

uint16_t display_get_height(void);

/*
 * Fill the entire display with an RGB565 colour.
 */

esp_err_t display_fill_color(uint16_t color);

/*
 * Perform the LCD hardware colour test.
 */

esp_err_t display_test_colors(void);

#include "lvgl.h"

esp_err_t display_lvgl_init(void);

bool display_lvgl_is_initialized(void);

lv_display_t *display_get_lvgl_handle(void);

#endif


