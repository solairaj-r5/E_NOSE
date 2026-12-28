#include "bios_config.h"
#include "touch.h"
#include "board_config.h"
#include "hal_i2c.h"

#include "esp_log.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_touch.h"
#include "esp_lcd_touch_spd2010.h"

static const char *TAG = "TOUCH";

static bool touch_initialized = false;

static esp_lcd_panel_io_handle_t touch_io = NULL;
static esp_lcd_touch_handle_t touch_handle = NULL;

esp_err_t touch_init(void)
{
    if (touch_initialized)
    {
        return ESP_OK;
    }

    if (!hal_i2c_is_initialized())
    {
        ESP_LOGE(TAG, "I2C HAL unavailable");
        return ESP_ERR_INVALID_STATE;
    }

    ESP_LOGI(TAG, "Initializing SPD2010 touchscreen");

    esp_err_t ret = hal_i2c_probe(BOARD_TOUCH_I2C_ADDR);

    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Touch controller not detected: %s",
                 esp_err_to_name(ret));

        return ret;
    }

    ESP_LOGI(TAG, "Touch controller detected at 0x%02X",
             BOARD_TOUCH_I2C_ADDR);

    const esp_lcd_panel_io_i2c_config_t io_config =
        ESP_LCD_TOUCH_IO_I2C_SPD2010_CONFIG();

    ret = esp_lcd_new_panel_io_i2c(
        hal_i2c_get_bus(),
        &io_config,
        &touch_io
    );

    if (ret != ESP_OK)
    {
        goto fail;
    }

    const esp_lcd_touch_config_t touch_config = {
        .x_max = BOARD_LCD_H_RES,
        .y_max = BOARD_LCD_V_RES,

        .rst_gpio_num = BOARD_TOUCH_RST_GPIO,
        .int_gpio_num = BOARD_TOUCH_INT_GPIO,

        .levels = {
            .reset = 0,
            .interrupt = 0
        },

        .flags = {
            .swap_xy = BOARD_TOUCH_SWAP_XY,
            .mirror_x = BOARD_TOUCH_MIRROR_X,
            .mirror_y = BOARD_TOUCH_MIRROR_Y
        }
    };

    ret = esp_lcd_touch_new_i2c_spd2010(
        touch_io,
        &touch_config,
        &touch_handle
    );

    if (ret != ESP_OK)
    {
        goto fail;
    }

    touch_initialized = true;

    ESP_LOGI(TAG, "SPD2010 touchscreen initialized");
    ESP_LOGI(TAG, "Touch resolution: %u x %u",
             BOARD_LCD_H_RES,
             BOARD_LCD_V_RES);

    return ESP_OK;

fail:

    ESP_LOGE(TAG, "Touch initialization failed: %s",
             esp_err_to_name(ret));

    if (touch_io != NULL)
    {
        esp_lcd_panel_io_del(touch_io);
        touch_io = NULL;
    }

    touch_handle = NULL;
    touch_initialized = false;

    return ret;
}

bool touch_is_initialized(void)
{
    return touch_initialized;
}

esp_err_t touch_read(touch_data_t *data)
{
    if (!bios_is_feature_enabled(BIOS_FEAT_TOUCH) && !bios_is_ui_active()) { return ESP_ERR_INVALID_STATE; }
    if (data == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    *data = (touch_data_t){0};

    if (!touch_initialized || touch_handle == NULL)
    {
        return ESP_ERR_INVALID_STATE;
    }

    esp_err_t ret = esp_lcd_touch_read_data(touch_handle);

    if (ret != ESP_OK)
    {
        return ret;
    }

    esp_lcd_touch_point_data_t points[1] = {0};

    uint8_t point_count = 0;

    ret = esp_lcd_touch_get_data(
        touch_handle,
        points,
        &point_count,
        1
    );

    if (ret != ESP_OK)
    {
        return ret;
    }

    if (point_count > 0)
    {
        data->x = points[0].x;
        data->y = points[0].y;
        data->strength = points[0].strength;
        data->pressed = true;
    }

    return ESP_OK;
}

/* ========================================
 * LVGL TOUCH INPUT INTEGRATION
 * ======================================== */

#include "lvgl.h"
#include "display.h"
#include "health_monitor.h"
#include "error_manager.h"

static lv_indev_t *lvgl_touch = NULL;

static bool lvgl_touch_initialized = false;

static uint16_t last_x = 0;
static uint16_t last_y = 0;

static uint32_t touch_errors = 0;

static void touch_lvgl_read(
    lv_indev_t *indev,
    lv_indev_data_t *data)
{
    if (!bios_is_feature_enabled(BIOS_FEAT_TOUCH) && !bios_is_ui_active()) { data->state = LV_INDEV_STATE_RELEASED; return; }
    (void)indev;

    data->state = LV_INDEV_STATE_RELEASED;

    data->point.x = last_x;
    data->point.y = last_y;

    touch_data_t reading = {0};

    esp_err_t ret = touch_read(&reading);

    if (ret != ESP_OK)
    {
        if (touch_errors < 3)
        {
            touch_errors++;
        }

        if (touch_errors == 1)
        {
            ESP_LOGW(TAG, "Touch read failed: %s",
                     esp_err_to_name(ret));
        }

        if (touch_errors == 3)
        {
            health_monitor_report_error(
                MODULE_TOUCH,
                ret
            );

            health_monitor_set_state(
                MODULE_TOUCH,
                MODULE_DEGRADED
            );

            touch_errors = 4;
        }

        return;
    }

    if (touch_errors > 0)
    {
        ESP_LOGI(TAG, "Touch communication restored");

        health_monitor_set_state(
            MODULE_TOUCH,
            MODULE_RUNNING
        );

        error_manager_clear(MODULE_TOUCH);

        touch_errors = 0;
    }

    health_monitor_heartbeat(MODULE_TOUCH);

    if (reading.pressed)
    {
        if (reading.x >= BOARD_LCD_H_RES ||
            reading.y >= BOARD_LCD_V_RES)
        {
            return;
        }

        last_x = reading.x;
        last_y = reading.y;

        data->point.x = last_x;
        data->point.y = last_y;

        data->state = LV_INDEV_STATE_PRESSED;
    }
}

esp_err_t touch_lvgl_init(void)
{
    if (lvgl_touch_initialized)
    {
        return ESP_OK;
    }

    if (!touch_initialized ||
        !display_lvgl_is_initialized())
    {
        return ESP_ERR_INVALID_STATE;
    }

    lvgl_touch = lv_indev_create();

    if (lvgl_touch == NULL)
    {
        return ESP_ERR_NO_MEM;
    }

    lv_indev_set_type(
        lvgl_touch,
        LV_INDEV_TYPE_POINTER
    );

    lv_indev_set_display(
        lvgl_touch,
        display_get_lvgl_handle()
    );

    lv_indev_set_read_cb(
        lvgl_touch,
        touch_lvgl_read
    );

    lvgl_touch_initialized = true;

    ESP_LOGI(TAG, "LVGL touch input initialized");

    return ESP_OK;
}

bool touch_lvgl_is_initialized(void)
{
    return lvgl_touch_initialized;
}

lv_indev_t *touch_get_lvgl_handle(void)
{
    return lvgl_touch;
}




