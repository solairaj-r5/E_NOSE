#include "display.h"
#include "board_config.h"

#include "hal_i2c.h"
#include "hal_spi.h"

#include "esp_log.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "DISPLAY";

static bool display_initialized = false;

/*
 * Reset LCD and touchscreen using the onboard
 * I2C GPIO expander.
 */

static esp_err_t display_reset_hardware(void)
{
    if (!hal_i2c_is_initialized())
    {
        ESP_LOGE(TAG, "I2C HAL is not initialized");

        return ESP_ERR_INVALID_STATE;
    }

    ESP_LOGI(TAG, "Starting LCD and touch hardware reset");

    i2c_master_dev_handle_t expander = NULL;

    esp_err_t ret = hal_i2c_add_device(
        BOARD_EXPANDER_ADDR,
        BOARD_EXPANDER_SPEED,
        &expander
    );

    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to register I/O expander");

        return ret;
    }

    uint8_t config = 0;
    uint8_t output = 0;

    const uint8_t reset_mask =
        BOARD_LCD_RESET_BIT |
        BOARD_TOUCH_RESET_BIT;

    /*
     * Read the existing configuration.
     */

    ret = hal_i2c_read_register(
        expander,
        BOARD_EXPANDER_REG_CONFIG,
        &config,
        1
    );

    if (ret != ESP_OK)
    {
        goto cleanup;
    }

    /*
     * Read the existing output register.
     */

    ret = hal_i2c_read_register(
        expander,
        BOARD_EXPANDER_REG_OUTPUT,
        &output,
        1
    );

    if (ret != ESP_OK)
    {
        goto cleanup;
    }

    /*
     * Set reset output latches HIGH before
     * configuring the pins as outputs.
     */

    output |= reset_mask;

    ret = hal_i2c_write_register(
        expander,
        BOARD_EXPANDER_REG_OUTPUT,
        output
    );

    if (ret != ESP_OK)
    {
        goto cleanup;
    }

    /*
     * Configure LCD and touch reset pins as outputs.
     */

    config &= (uint8_t)(~reset_mask);

    ret = hal_i2c_write_register(
        expander,
        BOARD_EXPANDER_REG_CONFIG,
        config
    );

    if (ret != ESP_OK)
    {
        goto cleanup;
    }

    vTaskDelay(pdMS_TO_TICKS(10) + 1);

    /*
     * Drive reset pins LOW.
     */

    output &= (uint8_t)(~reset_mask);

    ret = hal_i2c_write_register(
        expander,
        BOARD_EXPANDER_REG_OUTPUT,
        output
    );

    if (ret != ESP_OK)
    {
        goto cleanup;
    }

    vTaskDelay(pdMS_TO_TICKS(20) + 1);

    /*
     * Release LCD and touchscreen from reset.
     */

    output |= reset_mask;

    ret = hal_i2c_write_register(
        expander,
        BOARD_EXPANDER_REG_OUTPUT,
        output
    );

    if (ret != ESP_OK)
    {
        goto cleanup;
    }

    vTaskDelay(pdMS_TO_TICKS(150) + 1);

    ESP_LOGI(TAG, "LCD and touch reset sequence completed");

cleanup:

    /*
     * Release the temporary expander device handle.
     */

    {
        esp_err_t remove_ret =
            hal_i2c_remove_device(expander);

        if (remove_ret != ESP_OK)
        {
            ESP_LOGW(TAG, "Expander handle removal failed: %s",
                     esp_err_to_name(remove_ret));

            if (ret == ESP_OK)
            {
                ret = remove_ret;
            }
        }
    }

    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Hardware reset failed: %s",
                 esp_err_to_name(ret));
    }

    return ret;
}

/*
 * Check display initialization status.
 */

bool display_is_initialized(void)
{
    return display_initialized;
}


/*
 * Return display width.
 */

uint16_t display_get_width(void)
{
    return BOARD_LCD_H_RES;
}

/*
 * Return display height.
 */

uint16_t display_get_height(void)
{
    return BOARD_LCD_V_RES;
}

#include "driver/gpio.h"

#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_vendor.h"
#include "esp_lcd_spd2010.h"

#include "esp_heap_caps.h"

#include "freertos/semphr.h"

static esp_lcd_panel_io_handle_t panel_io = NULL;

static esp_lcd_panel_handle_t panel_handle = NULL;

static SemaphoreHandle_t transfer_done = NULL;

static uint16_t *color_buffer = NULL;

static bool backlight_initialized = false;

bool display_is_backlight_initialized(void)
{
    return backlight_initialized;
}

static bool transfer_faulted = false;

/*
 * LCD DMA transfer completion callback.
 */

static bool lcd_color_done(
    esp_lcd_panel_io_handle_t io,
    esp_lcd_panel_io_event_data_t *edata,
    void *user_ctx)
{
    (void)io;
    (void)edata;
    (void)user_ctx;

    BaseType_t task_woken = pdFALSE;

    if (transfer_done != NULL)
    {
        xSemaphoreGiveFromISR(
            transfer_done,
            &task_woken
        );
    }

    return task_woken == pdTRUE;
}

/*
 * Configure the LCD backlight GPIO.
 */

static esp_err_t display_init_backlight(void)
{
    gpio_config_t config = {
        .pin_bit_mask = 1ULL << BOARD_LCD_BL,
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE
    };

    esp_err_t ret = gpio_config(&config);

    if (ret != ESP_OK)
    {
        return ret;
    }

    ret = gpio_set_level(
        BOARD_LCD_BL,
        BOARD_LCD_BL_OFF
    );

    if (ret == ESP_OK)
    {
        backlight_initialized = true;
    }

    return ret;
}

/*
 * Initialize the SPD2010 LCD controller.
 */

esp_err_t display_init(void)
{
    if (display_initialized)
    {
        return ESP_OK;
    }

    if (!hal_i2c_is_initialized() ||
        !hal_spi_is_initialized())
    {
        ESP_LOGE(TAG, "Required HAL interfaces unavailable");

        return ESP_ERR_INVALID_STATE;
    }

    ESP_LOGI(TAG, "Initializing SPD2010 LCD");

    esp_err_t ret = display_init_backlight();

    if (ret != ESP_OK)
    {
        goto fail;
    }

    ret = display_reset_hardware();

    if (ret != ESP_OK)
    {
        goto fail;
    }

    /*
     * Allocate the DMA completion semaphore.
     */

    transfer_done = xSemaphoreCreateBinary();

    if (transfer_done == NULL)
    {
        ret = ESP_ERR_NO_MEM;

        goto fail;
    }

    /*
     * Allocate the DMA-capable colour buffer.
     */

    size_t buffer_size =
        hal_spi_get_max_transfer_size();

    color_buffer = heap_caps_malloc(
        buffer_size,
        MALLOC_CAP_DMA |
        MALLOC_CAP_INTERNAL
    );

    if (color_buffer == NULL)
    {
        ret = ESP_ERR_NO_MEM;

        goto fail;
    }

    ESP_LOGI(TAG, "DMA buffer allocated: %u bytes",
             (unsigned int)buffer_size);

    /*
     * Create the SPD2010 QSPI panel interface.
     */

    const esp_lcd_panel_io_spi_config_t io_config =
        SPD2010_PANEL_IO_QSPI_CONFIG(
            BOARD_LCD_CS,
            lcd_color_done,
            NULL
        );

    ret = esp_lcd_new_panel_io_spi(
        (esp_lcd_spi_bus_handle_t)hal_spi_get_host(),
        &io_config,
        &panel_io
    );

    if (ret != ESP_OK)
    {
        goto fail;
    }

    ESP_LOGI(TAG, "LCD panel I/O created");

    /*
     * Configure the SPD2010 vendor driver.
     */

    spd2010_vendor_config_t vendor_config = {
        .flags = {
            .use_qspi_interface = 1
        }
    };

    const esp_lcd_panel_dev_config_t panel_config = {
        .reset_gpio_num = BOARD_LCD_RESET_GPIO,
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = BOARD_LCD_BPP,
        .vendor_config = &vendor_config
    };

    ret = esp_lcd_new_panel_spd2010(
        panel_io,
        &panel_config,
        &panel_handle
    );

    if (ret != ESP_OK)
    {
        goto fail;
    }

    ESP_LOGI(TAG, "SPD2010 panel created");

    /*
     * Reset and initialize the panel.
     */

    ret = esp_lcd_panel_reset(panel_handle);

    if (ret != ESP_OK)
    {
        goto fail;
    }

    ret = esp_lcd_panel_init(panel_handle);

    if (ret != ESP_OK)
    {
        goto fail;
    }

    ret = esp_lcd_panel_disp_on_off(
        panel_handle,
        true
    );

    if (ret != ESP_OK)
    {
        goto fail;
    }

    transfer_faulted = false;

    display_initialized = true;

    ESP_LOGI(TAG, "SPD2010 LCD initialized successfully");

    ESP_LOGI(TAG, "Resolution: %u x %u",
             (unsigned int)BOARD_LCD_H_RES,
             (unsigned int)BOARD_LCD_V_RES);

    ESP_LOGI(TAG, "Colour format: RGB565");

    return ESP_OK;

fail:

    ESP_LOGE(TAG, "LCD initialization failed: %s",
             esp_err_to_name(ret));

    if (backlight_initialized)
    {
        gpio_set_level(
            BOARD_LCD_BL,
            BOARD_LCD_BL_OFF
        );
    }

    if (panel_handle != NULL)
    {
        esp_lcd_panel_del(panel_handle);

        panel_handle = NULL;
    }

    if (panel_io != NULL)
    {
        esp_lcd_panel_io_del(panel_io);

        panel_io = NULL;
    }

    if (color_buffer != NULL)
    {
        heap_caps_free(color_buffer);

        color_buffer = NULL;
    }

    if (transfer_done != NULL)
    {
        vSemaphoreDelete(transfer_done);

        transfer_done = NULL;
    }

    display_initialized = false;

    return ret;
}

/*
 * Enable or disable the LCD backlight.
 */

esp_err_t display_set_backlight(bool enable)
{
    if (!backlight_initialized)
    {
        ESP_LOGE(TAG, "Backlight GPIO is not initialized");

        return ESP_ERR_INVALID_STATE;
    }

    esp_err_t ret = gpio_set_level(
        BOARD_LCD_BL,
        enable ? BOARD_LCD_BL_ON : BOARD_LCD_BL_OFF
    );

    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Backlight control failed: %s",
                 esp_err_to_name(ret));

        return ret;
    }

    ESP_LOGI(TAG, "LCD backlight: %s",
             enable ? "ON" : "OFF");

    return ESP_OK;
}

#define DISPLAY_TRANSFER_TIMEOUT_MS 1000

/*
 * Transfer a rectangular block of pixels.
 *
 * End coordinates are exclusive.
 */

static esp_err_t display_transfer_pixels(
    int x_start,
    int y_start,
    int x_end,
    int y_end,
    const void *pixels)
{
    if (!display_initialized ||
        panel_handle == NULL ||
        transfer_done == NULL ||
        transfer_faulted)
    {
        return ESP_ERR_INVALID_STATE;
    }

    /*
     * Validate pixel data and coordinates.
     */

    if (pixels == NULL ||
        x_start < 0 ||
        y_start < 0 ||
        x_end <= x_start ||
        y_end <= y_start ||
        x_end > BOARD_LCD_H_RES ||
        y_end > BOARD_LCD_V_RES)
    {
        return ESP_ERR_INVALID_ARG;
    }

    size_t transfer_size =
        (size_t)(x_end - x_start) *
        (size_t)(y_end - y_start) *
        (BOARD_LCD_BPP / 8);

    if (transfer_size > hal_spi_get_max_transfer_size())
    {
        ESP_LOGE(TAG, "Pixel transfer exceeds DMA capacity");

        return ESP_ERR_INVALID_SIZE;
    }

    /*
     * Clear any previous completion notification.
     */

    xSemaphoreTake(transfer_done, 0);

    /*
     * Start the LCD pixel transfer.
     */

    esp_err_t ret = esp_lcd_panel_draw_bitmap(
        panel_handle,
        x_start,
        y_start,
        x_end,
        y_end,
        pixels
    );

    if (ret != ESP_OK)
    {
        transfer_faulted = true;

        ESP_LOGE(TAG, "LCD pixel transfer failed: %s",
                 esp_err_to_name(ret));

        return ret;
    }

    /*
     * Wait for DMA transfer completion.
     */

    if (xSemaphoreTake(
            transfer_done,
            pdMS_TO_TICKS(DISPLAY_TRANSFER_TIMEOUT_MS))
        != pdTRUE)
    {
        transfer_faulted = true;

        ESP_LOGE(TAG, "LCD DMA transfer timeout");

        ESP_LOGE(TAG, "Further pixel transfers blocked");

        return ESP_ERR_TIMEOUT;
    }

    return ESP_OK;
}

/*
 * Fill the entire LCD with an RGB565 colour.
 */

esp_err_t display_fill_color(uint16_t color)
{
    if (!display_initialized ||
        color_buffer == NULL ||
        transfer_faulted)
    {
        return ESP_ERR_INVALID_STATE;
    }

    /*
     * Convert RGB565 to LCD byte order.
     */

    uint16_t lcd_color =
        (uint16_t)((color << 8) | (color >> 8));

    /*
     * Fill the reusable DMA colour buffer.
     */

    size_t pixel_count =
        (size_t)BOARD_LCD_H_RES *
        BOARD_LCD_BUFFER_LINES;

    for (size_t i = 0; i < pixel_count; i++)
    {
        color_buffer[i] = lcd_color;
    }

    /*
     * Transfer the screen in blocks.
     */

    for (int y = 0;
         y < BOARD_LCD_V_RES;
         y += BOARD_LCD_BUFFER_LINES)
    {
        int y_end = y + BOARD_LCD_BUFFER_LINES;

        if (y_end > BOARD_LCD_V_RES)
        {
            y_end = BOARD_LCD_V_RES;
        }

        esp_err_t ret = display_transfer_pixels(
            0,
            y,
            BOARD_LCD_H_RES,
            y_end,
            color_buffer
        );

        if (ret != ESP_OK)
        {
            ESP_LOGE(TAG, "Colour fill failed at row %d", y);

            return ret;
        }
    }

    ESP_LOGI(TAG, "Display filled with colour 0x%04X",
             (unsigned int)color);

    return ESP_OK;
}

#define DISPLAY_COLOR_TEST_DELAY_MS 2000

/*
 * Perform the LCD hardware colour test.
 */

esp_err_t display_test_colors(void)
{
    if (!display_initialized || transfer_faulted)
    {
        ESP_LOGE(TAG, "Display is not ready for colour testing");

        return ESP_ERR_INVALID_STATE;
    }

    static const struct
    {
        const char *name;
        uint16_t color;

    } tests[] = {
        {"RED",   DISPLAY_COLOR_RED},
        {"GREEN", DISPLAY_COLOR_GREEN},
        {"BLUE",  DISPLAY_COLOR_BLUE},
        {"BLACK", DISPLAY_COLOR_BLACK},
        {"WHITE", DISPLAY_COLOR_WHITE}
    };

    const size_t test_count =
        sizeof(tests) / sizeof(tests[0]);

    ESP_LOGI(TAG, "====================================");

    ESP_LOGI(TAG, "Starting LCD hardware colour test");

    ESP_LOGI(TAG, "Total colour tests: %u",
             (unsigned int)test_count);

    ESP_LOGI(TAG, "====================================");

    /*
     * Fill the display with the first colour
     * before enabling the backlight.
     */

    esp_err_t ret = display_fill_color(tests[0].color);

    if (ret != ESP_OK)
    {
        goto fail;
    }

    ret = display_set_backlight(true);

    if (ret != ESP_OK)
    {
        goto fail;
    }

    /*
     * Execute each colour test.
     */

    for (size_t i = 0; i < test_count; i++)
    {
        ESP_LOGI(TAG, "[T%02u] Testing %s",
                 (unsigned int)(i + 1),
                 tests[i].name);

        if (i != 0)
        {
            ret = display_fill_color(tests[i].color);

            if (ret != ESP_OK)
            {
                ESP_LOGE(TAG, "[T%02u] Transfer FAILED",
                         (unsigned int)(i + 1));

                goto fail;
            }
        }

        vTaskDelay(
            pdMS_TO_TICKS(DISPLAY_COLOR_TEST_DELAY_MS)
        );

        ESP_LOGI(TAG, "[T%02u] Transfer completed: %s",
                 (unsigned int)(i + 1),
                 tests[i].name);
    }

    ESP_LOGI(TAG, "====================================");

    ESP_LOGI(TAG, "All 5 colour transfers completed");

    ESP_LOGI(TAG, "Physical colour verification required");

    ESP_LOGI(TAG, "====================================");

    return ESP_OK;

fail:

    ESP_LOGE(TAG, "LCD colour test failed: %s",
             esp_err_to_name(ret));

    /*
     * Disable the backlight after a test failure.
     */

    display_set_backlight(false);

    return ret;
}

/* ========================================
 * LVGL DISPLAY INTEGRATION
 * ======================================== */

#include "lvgl.h"
#include "esp_timer.h"

static lv_display_t *lvgl_display = NULL;

static esp_timer_handle_t lvgl_tick_timer = NULL;

static uint8_t *lvgl_buffer1 = NULL;
static uint8_t *lvgl_buffer2 = NULL;

static bool lvgl_display_initialized = false;

static void display_lvgl_tick(void *arg)
{
    (void)arg;

    lv_tick_inc(BOARD_LVGL_TICK_MS);
}

static void display_lvgl_flush(
    lv_display_t *disp,
    const lv_area_t *area,
    uint8_t *px_map)
{
    if (!transfer_faulted)
    {
        uint32_t width =
            area->x2 - area->x1 + 1;

        uint32_t height =
            area->y2 - area->y1 + 1;

        lv_draw_sw_rgb565_swap(
            px_map,
            width * height
        );

        esp_err_t ret = display_transfer_pixels(
            area->x1,
            area->y1,
            area->x2 + 1,
            area->y2 + 1,
            px_map
        );

        if (ret != ESP_OK)
        {
            transfer_faulted = true;

            ESP_LOGE(TAG, "LVGL flush failed: %s",
                     esp_err_to_name(ret));
        }
    }

    lv_display_flush_ready(disp);
}

esp_err_t display_lvgl_init(void)
{
    if (lvgl_display_initialized)
    {
        return ESP_OK;
    }

    if (!display_initialized || transfer_faulted)
    {
        return ESP_ERR_INVALID_STATE;
    }

    ESP_LOGI(TAG, "Initializing LVGL display");

    esp_err_t ret = ESP_OK;

    size_t buffer_size =
        hal_spi_get_max_transfer_size();

    lvgl_buffer1 = heap_caps_malloc(
        buffer_size,
        MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL
    );

    lvgl_buffer2 = heap_caps_malloc(
        buffer_size,
        MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL
    );

    if (lvgl_buffer1 == NULL ||
        lvgl_buffer2 == NULL)
    {
        ret = ESP_ERR_NO_MEM;
        goto fail;
    }

    lvgl_display = lv_display_create(
        BOARD_LCD_H_RES,
        BOARD_LCD_V_RES
    );

    if (lvgl_display == NULL)
    {
        ret = ESP_ERR_NO_MEM;
        goto fail;
    }

    lv_display_set_color_format(
        lvgl_display,
        LV_COLOR_FORMAT_RGB565
    );

    lv_display_set_buffers(
        lvgl_display,
        lvgl_buffer1,
        lvgl_buffer2,
        buffer_size,
        LV_DISPLAY_RENDER_MODE_PARTIAL
    );

    lv_display_set_flush_cb(
        lvgl_display,
        display_lvgl_flush
    );

    const esp_timer_create_args_t timer_args = {
        .callback = display_lvgl_tick,
        .name = "lvgl_tick"
    };

    ret = esp_timer_create(
        &timer_args,
        &lvgl_tick_timer
    );

    if (ret != ESP_OK)
    {
        goto fail;
    }

    ret = esp_timer_start_periodic(
        lvgl_tick_timer,
        BOARD_LVGL_TICK_MS * 1000
    );

    if (ret != ESP_OK)
    {
        goto fail;
    }

    lvgl_display_initialized = true;

    ESP_LOGI(TAG, "LVGL display initialized");

    ESP_LOGI(TAG, "LVGL buffer size: %u bytes each",
             (unsigned int)buffer_size);

    ESP_LOGI(TAG, "LVGL tick: %u ms",
             BOARD_LVGL_TICK_MS);

    return ESP_OK;

fail:

    ESP_LOGE(TAG, "LVGL initialization failed: %s",
             esp_err_to_name(ret));

    if (lvgl_tick_timer != NULL)
    {
        esp_timer_stop(lvgl_tick_timer);
        esp_timer_delete(lvgl_tick_timer);
        lvgl_tick_timer = NULL;
    }

    if (lvgl_display != NULL)
    {
        lv_display_delete(lvgl_display);
        lvgl_display = NULL;
    }

    if (lvgl_buffer1 != NULL)
    {
        heap_caps_free(lvgl_buffer1);
        lvgl_buffer1 = NULL;
    }

    if (lvgl_buffer2 != NULL)
    {
        heap_caps_free(lvgl_buffer2);
        lvgl_buffer2 = NULL;
    }

    return ret;
}

bool display_lvgl_is_initialized(void)
{
    return lvgl_display_initialized &&
           !transfer_faulted;
}

lv_display_t *display_get_lvgl_handle(void)
{
    return lvgl_display;
}



