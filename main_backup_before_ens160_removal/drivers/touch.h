#ifndef TOUCH_H
#define TOUCH_H

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

/*
 * Touchscreen data structure.
 */

typedef struct
{
    uint16_t x;
    uint16_t y;
    uint16_t strength;
    bool pressed;

} touch_data_t;

/*
 * Initialize the SPD2010 touchscreen controller.
 */

esp_err_t touch_init(void);

/*
 * Check touchscreen initialization status.
 */

bool touch_is_initialized(void);

/*
 * Read touchscreen coordinates and press state.
 */

esp_err_t touch_read(touch_data_t *data);

#include "lvgl.h"

esp_err_t touch_lvgl_init(void);

bool touch_lvgl_is_initialized(void);

lv_indev_t *touch_get_lvgl_handle(void);

#endif

