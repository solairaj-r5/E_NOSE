#include "ens160_service.h"
#include "ens160.h"
#include "data_manager.h"
#include "app_config.h"
#include "health_monitor.h"
#include "error_manager.h"

#include "esp_log.h"
#include "esp_timer.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "ENS160_SERVICE";
static TaskHandle_t task_handle = NULL;

static void invalidate_data(void)
{
    ens160_data_t data = {0};
    data.valid = false;
    data_manager_set_ens160(&data);
}

static void ens160_task(void *arg)
{
    (void)arg;
    uint32_t consecutive_errors = 0;

    ESP_LOGI(TAG, "ENS160 task started on Core %d", xPortGetCoreID());
    health_monitor_set_state(MODULE_ENS160, MODULE_INITIALIZING);

    while (1)
    {
        if (!ens160_is_initialized())
        {
            esp_err_t ret = ens160_init();
            if (ret != ESP_OK)
            {
                invalidate_data();
                health_monitor_report_error(MODULE_ENS160, ret);
                health_monitor_set_state(MODULE_ENS160, MODULE_OFFLINE);
                vTaskDelay(pdMS_TO_TICKS(RECOVERY_INTERVAL_MS));
                health_monitor_record_recovery(MODULE_ENS160);
                continue;
            }
        }

        /* Feed live ambient T/RH compensation from BMP280/DHT11 if available */
        bmp280_data_t bmp = {0};
        dht11_data_t dht = {0};
        data_manager_get_bmp280(&bmp);
        data_manager_get_dht11(&dht);

        float comp_temp = bmp.valid ? bmp.temperature_c : (dht.valid ? dht.temperature_c : 25.0f);
        float comp_rh = dht.valid ? dht.humidity_pct : 50.0f;
        ens160_set_env_compensation(comp_temp, comp_rh);

        ens160_reading_t reading = {0};
        esp_err_t ret = ens160_read(&reading);

        if (ret == ESP_OK)
        {
            ens160_data_t data = {
                .aqi = reading.aqi,
                .tvoc_ppb = reading.tvoc_ppb,
                .eco2_ppm = reading.eco2_ppm,
                .validity = reading.validity,
                .timestamp_ms = esp_timer_get_time() / 1000,
                .valid = true,
            };

            if (data_manager_set_ens160(&data) == ESP_OK)
            {
                consecutive_errors = 0;
                health_monitor_set_state(MODULE_ENS160, MODULE_RUNNING);
                error_manager_clear(MODULE_ENS160);
                health_monitor_heartbeat(MODULE_ENS160);

                ESP_LOGI(TAG, "AQI: %u | TVOC: %u ppb | eCO2: %u ppm",
                         reading.aqi, reading.tvoc_ppb, reading.eco2_ppm);

                vTaskDelay(pdMS_TO_TICKS(ENS160_SAMPLE_INTERVAL_MS));
                continue;
            }
        }

        if (consecutive_errors < MAX_CONSECUTIVE_ERRORS)
        {
            consecutive_errors++;
        }

        invalidate_data();
        health_monitor_report_error(MODULE_ENS160, ret);

        if (consecutive_errors >= MAX_CONSECUTIVE_ERRORS)
        {
            health_monitor_set_state(MODULE_ENS160, MODULE_OFFLINE);
            vTaskDelay(pdMS_TO_TICKS(RECOVERY_INTERVAL_MS));
            health_monitor_record_recovery(MODULE_ENS160);
        }
        else
        {
            health_monitor_set_state(MODULE_ENS160, MODULE_DEGRADED);
            vTaskDelay(pdMS_TO_TICKS(ENS160_SAMPLE_INTERVAL_MS));
        }
    }
}

esp_err_t ens160_service_start(void)
{
    if (task_handle != NULL)
    {
        return ESP_OK;
    }

    BaseType_t result = xTaskCreatePinnedToCore(
        ens160_task,
        "ens160_task",
        ENS160_TASK_STACK_SIZE,
        NULL,
        ENS160_TASK_PRIORITY,
        &task_handle,
        ENS160_TASK_CORE
    );

    return (result == pdPASS) ? ESP_OK : ESP_ERR_NO_MEM;
}
