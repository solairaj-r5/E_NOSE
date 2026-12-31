#include "bmp280_service.h"
#include "bmp280.h"
#include "bios_config.h"
#include "data_manager.h"
#include "app_config.h"
#include "health_monitor.h"
#include "error_manager.h"

#include "esp_log.h"
#include "esp_timer.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "BMP280_SERVICE";

static TaskHandle_t task_handle = NULL;

static void invalidate_data(void)
{
    bmp280_data_t data = {0};
    data.valid = false;
    data_manager_set_bmp280(&data);
}

static void bmp280_task(void *arg)
{
    (void)arg;

    uint32_t consecutive_errors = 0;

    if (!bios_is_feature_enabled(BIOS_FEAT_BMP280))
    {
        ESP_LOGW(TAG, "BMP280 disabled by BIOS feature gate; terminating task");
        invalidate_data();
        health_monitor_set_state(MODULE_BMP280, MODULE_OFFLINE);
        task_handle = NULL;
        vTaskDelete(NULL);
        return;
    }

    ESP_LOGI(TAG, "Sensor task started on Core %d", xPortGetCoreID());

    health_monitor_set_state(
        MODULE_BMP280,
        MODULE_INITIALIZING
    );

    while (1)
    {
        if (!bmp280_is_initialized())
        {
            esp_err_t ret = bmp280_init();

            if (ret != ESP_OK)
            {
                invalidate_data();

                health_monitor_report_error(
                    MODULE_BMP280,
                    ret
                );

                health_monitor_set_state(
                    MODULE_BMP280,
                    MODULE_OFFLINE
                );

                vTaskDelay(
                    pdMS_TO_TICKS(RECOVERY_INTERVAL_MS)
                );

                health_monitor_record_recovery(
                    MODULE_BMP280
                );

                continue;
            }
        }

        bmp280_reading_t reading = {0};
        esp_err_t ret = bmp280_read(&reading);

        if (ret == ESP_OK)
        {
            bmp280_data_t data = {
                .temperature_c = reading.temperature_c,
                .pressure_pa = reading.pressure_pa,
                .pressure_hpa = reading.pressure_hpa,
                .timestamp_ms = esp_timer_get_time() / 1000,
                .valid = true
            };

            ret = data_manager_set_bmp280(&data);

            if (ret == ESP_OK)
            {
                if (consecutive_errors > 0)
                {
                    ESP_LOGI(TAG, "Sensor data restored");
                }

                consecutive_errors = 0;

                health_monitor_set_state(
                    MODULE_BMP280,
                    MODULE_RUNNING
                );

                error_manager_clear(MODULE_BMP280);
                health_monitor_heartbeat(MODULE_BMP280);

                ESP_LOGI(
                    TAG,
                    "Temperature: %.2f C | Pressure: %.2f hPa (%.1f Pa)",
                    reading.temperature_c,
                    reading.pressure_hpa,
                    reading.pressure_pa
                );

                vTaskDelay(
                    pdMS_TO_TICKS(BMP280_SAMPLE_INTERVAL_MS)
                );

                continue;
            }
        }

        if (consecutive_errors < MAX_CONSECUTIVE_ERRORS)
        {
            consecutive_errors++;
        }

        invalidate_data();

        health_monitor_report_error(
            MODULE_BMP280,
            ret
        );

        ESP_LOGW(TAG, "Measurement failed (%lu/%d): %s",
                 (unsigned long)consecutive_errors,
                 MAX_CONSECUTIVE_ERRORS,
                 esp_err_to_name(ret));

        if (consecutive_errors >= MAX_CONSECUTIVE_ERRORS)
        {
            /* Release handle so next recovery cycle re-probes and re-initializes */
            bmp280_deinit();

            health_monitor_set_state(
                MODULE_BMP280,
                MODULE_OFFLINE
            );

            vTaskDelay(
                pdMS_TO_TICKS(RECOVERY_INTERVAL_MS)
            );

            health_monitor_record_recovery(
                MODULE_BMP280
            );
        }
        else
        {
            health_monitor_set_state(
                MODULE_BMP280,
                MODULE_DEGRADED
            );

            health_monitor_heartbeat(MODULE_BMP280);

            vTaskDelay(
                pdMS_TO_TICKS(BMP280_SAMPLE_INTERVAL_MS)
            );
        }
    }
}

esp_err_t bmp280_service_start(void)
{
    if (!bios_is_feature_enabled(BIOS_FEAT_BMP280))
    {
        ESP_LOGW(TAG, "BMP280 disabled in BIOS; skipping service start");
        health_monitor_set_state(MODULE_BMP280, MODULE_OFFLINE);
        return ESP_ERR_NOT_SUPPORTED;
    }

    if (task_handle != NULL)
    {
        return ESP_OK;
    }

    BaseType_t result = xTaskCreatePinnedToCore(
        bmp280_task,
        "bmp280_task",
        BMP280_TASK_STACK_SIZE,
        NULL,
        BMP280_TASK_PRIORITY,
        &task_handle,
        BMP280_TASK_CORE
    );

    if (result != pdPASS)
    {
        task_handle = NULL;
        return ESP_ERR_NO_MEM;
    }

    return ESP_OK;
}
