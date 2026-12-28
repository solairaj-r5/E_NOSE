#include "bios_config.h"
#include "ui_service.h"
#include "display.h"
#include "touch.h"
#include "ui.h"
#include "lvgl.h"
#include "app_config.h"
#include "health_monitor.h"
#include "driver/gpio.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "UI_SERVICE";
static bool s_boot_into_bios = false;

static uint32_t lvgl_tick_get_cb(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000ULL);
}

static void ui_task(void *param)
{
    (void)param;
    ESP_LOGI(TAG, "UI task started on Core %d", xPortGetCoreID());

    lv_init();
    lv_tick_set_cb(lvgl_tick_get_cb);

    if (display_lvgl_init() != ESP_OK)
    {
        health_monitor_set_state(MODULE_UI, MODULE_FAILED);
        vTaskDelete(NULL);
        return;
    }

    touch_lvgl_init();

    if (ui_init() != ESP_OK)
    {
        health_monitor_set_state(MODULE_UI, MODULE_FAILED);
        vTaskDelete(NULL);
        return;
    }

    if (s_boot_into_bios)
    {
        ui_show_bios();
    }

    display_set_backlight(true);
    health_monitor_set_state(MODULE_UI, MODULE_RUNNING);
    ESP_LOGI(TAG, "UI service running (%s)", s_boot_into_bios ? "BIOS SETUP" : "OS DASHBOARD");

    int64_t last_ui_us = esp_timer_get_time();
    int64_t last_heap_us = last_ui_us;
    uint32_t boot_hold_ms = 0;

    while (1)
    {
        uint32_t wait_ms = lv_timer_handler();
        if (wait_ms > 20)
        {
            wait_ms = 20;
        }
        else if (wait_ms < 5)
        {
            wait_ms = 5;
        }

        vTaskDelay(pdMS_TO_TICKS(wait_ms));
        int64_t now_us = esp_timer_get_time();
        health_monitor_heartbeat(MODULE_UI);

        /* Long-press BOOT button (GPIO0) for 2000ms anytime while running to open BIOS Setup */
        if (!s_boot_into_bios)
        {
            if (gpio_get_level(GPIO_NUM_0) == 0)
            {
                boot_hold_ms += wait_ms;
                if (boot_hold_ms >= 2000)
                {
                    ESP_LOGW(TAG, "BOOT button held 2s -> Opening BIOS SETUP");
                    s_boot_into_bios = true;
                    ui_show_bios();
                    boot_hold_ms = 0;
                }
            }
            else
            {
                boot_hold_ms = 0;
            }
        }

        if (!s_boot_into_bios && (now_us - last_ui_us) >= 250000)
        {
            ui_update();
            last_ui_us = now_us;
        }

        if ((now_us - last_heap_us) >= 10000000)
        {
            ESP_LOGI(TAG, "Internal heap: %u bytes | PSRAM: %u bytes",
                     (unsigned int)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                     (unsigned int)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
            last_heap_us = now_us;
        }
    }
}

esp_err_t ui_service_init(void)
{
    health_monitor_set_state(MODULE_UI, MODULE_INITIALIZING);
    return ESP_OK;
}

esp_err_t ui_service_start(bool start_in_bios)
{
    s_boot_into_bios = start_in_bios;
    BaseType_t res = xTaskCreatePinnedToCore(
        ui_task,
        "ui_task",
        UI_TASK_STACK_SIZE,
        NULL,
        UI_TASK_PRIORITY,
        NULL,
        UI_TASK_CORE
    );
    return (res == pdPASS) ? ESP_OK : ESP_FAIL;
}



