#include "dht11_service.h"
#include "dht11.h"
#include "data_manager.h"
#include "app_config.h"
#include "health_monitor.h"
#include "error_manager.h"

#include "esp_log.h"
#include "esp_timer.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "DHT11_SERVICE";
static TaskHandle_t task_handle = NULL;

static void invalidate_data(void)
{
    dht11_data_t data = {0};
    data.valid = false;
    data_manager_set_dht11(&data);
}

static void dht11_task(void *arg)
{
    (void)arg;
    uint32_t consecutive_errors = 0;

    ESP_LOGI(TAG, "DHT11 task started on Core %d", xPortGetCoreID());
    health_monitor_set_state(MODULE_DHT11, MODULE_INITIALIZING);

    /* Allow DHT11 sensor 1.5s power-up stabilization */
    vTaskDelay(pdMS_TO_TICKS(1500));

    while (1)
    {
        if (!dht11_is_initialized())
        {
            esp_err_t ret = dht11_init();
            if (ret != ESP_OK)
            {
                invalidate_data();
                health_monitor_report_error(MODULE_DHT11, ret);
                health_monitor_set_state(MODULE_DHT11, MODULE_OFFLINE);
                vTaskDelay(pdMS_TO_TICKS(RECOVERY_INTERVAL_MS));
                health_monitor_record_recovery(MODULE_DHT11);
                continue;
            }
        }

        dht11_reading_t reading = {0};
        esp_err_t ret = dht11_read(&reading);

        if (ret == ESP_OK)
        {
            dht11_data_t data = {
                .temperature_c = reading.temperature_c,
                .humidity_pct = reading.humidity_pct,
                .timestamp_ms = esp_timer_get_time() / 1000,
                .valid = true,
            };

            if (data_manager_set_dht11(&data) == ESP_OK)
            {
                consecutive_errors = 0;
                health_monitor_set_state(MODULE_DHT11, MODULE_RUNNING);
                error_manager_clear(MODULE_DHT11);
                health_monitor_heartbeat(MODULE_DHT11);

                ESP_LOGI(TAG, "Temp: %.1f C | Humidity: %.1f %%",
                         reading.temperature_c, reading.humidity_pct);

                vTaskDelay(pdMS_TO_TICKS(DHT11_SAMPLE_INTERVAL_MS));
                continue;
            }
        }

        if (consecutive_errors < MAX_CONSECUTIVE_ERRORS)
        {
            consecutive_errors++;
        }

        invalidate_data();
        health_monitor_report_error(MODULE_DHT11, ret);

        if (consecutive_errors >= MAX_CONSECUTIVE_ERRORS)
        {
            health_monitor_set_state(MODULE_DHT11, MODULE_OFFLINE);
            vTaskDelay(pdMS_TO_TICKS(RECOVERY_INTERVAL_MS));
            health_monitor_record_recovery(MODULE_DHT11);
        }
        else
        {
            health_monitor_set_state(MODULE_DHT11, MODULE_DEGRADED);
            vTaskDelay(pdMS_TO_TICKS(DHT11_SAMPLE_INTERVAL_MS));
        }
    }
}

esp_err_t dht11_service_start(void)
{
    if (task_handle != NULL)
    {
        return ESP_OK;
    }

    BaseType_t result = xTaskCreatePinnedToCore(
        dht11_task,
        "dht11_task",
        DHT11_TASK_STACK_SIZE,
        NULL,
        DHT11_TASK_PRIORITY,
        &task_handle,
        DHT11_TASK_CORE
    );

    return (result == pdPASS) ? ESP_OK : ESP_ERR_NO_MEM;
}
