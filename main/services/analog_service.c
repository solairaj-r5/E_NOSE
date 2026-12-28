#include "analog_service.h"
#include "analog_sensors.h"
#include "data_manager.h"
#include "app_config.h"
#include "bios_config.h"
#include "health_monitor.h"
#include "error_manager.h"

#include "esp_log.h"
#include "esp_timer.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "ANALOG_SERVICE";

static TaskHandle_t mq135_task_handle = NULL;
static TaskHandle_t mq4_task_handle = NULL;
static TaskHandle_t soil_task_handle = NULL;

static void mq135_task(void *arg)
{
    (void)arg;
    uint32_t consecutive_errors = 0;
    int64_t start_ms = esp_timer_get_time() / 1000;

    health_monitor_set_state(MODULE_MQ135, MODULE_INITIALIZING);

    while (1)
    {
        if (!mq135_is_initialized())
        {
            esp_err_t ret = mq135_init();
            if (ret != ESP_OK)
            {
                mq_sensor_data_t inv = {0};
                data_manager_set_mq135(&inv);
                health_monitor_report_error(MODULE_MQ135, ret);
                health_monitor_set_state(MODULE_MQ135, MODULE_OFFLINE);
                vTaskDelay(pdMS_TO_TICKS(RECOVERY_INTERVAL_MS));
                health_monitor_record_recovery(MODULE_MQ135);
                continue;
            }
        }

        mq_reading_t reading = {0};
        esp_err_t ret = mq135_read(&reading);

        if (ret == ESP_OK)
        {
            int64_t now_ms = esp_timer_get_time() / 1000;
            mq_sensor_data_t data = {
                .raw_adc = reading.raw_adc,
                .pin_mv = reading.pin_mv,
                .sensor_mv = reading.sensor_mv,
                .ratio = reading.ratio,
                .warmed_up = ((now_ms - start_ms) >= MQ_WARMUP_TIME_MS),
                .timestamp_ms = now_ms,
                .valid = true,
            };

            if (data_manager_set_mq135(&data) == ESP_OK)
            {
                consecutive_errors = 0;
                health_monitor_set_state(MODULE_MQ135, MODULE_RUNNING);
                error_manager_clear(MODULE_MQ135);
                health_monitor_heartbeat(MODULE_MQ135);
                vTaskDelay(pdMS_TO_TICKS(ANALOG_SAMPLE_INTERVAL_MS));
                continue;
            }
        }

        if (consecutive_errors < MAX_CONSECUTIVE_ERRORS)
        {
            consecutive_errors++;
        }

        mq_sensor_data_t inv = {0};
        data_manager_set_mq135(&inv);
        health_monitor_report_error(MODULE_MQ135, ret);

        if (consecutive_errors >= MAX_CONSECUTIVE_ERRORS)
        {
            health_monitor_set_state(MODULE_MQ135, MODULE_OFFLINE);
            vTaskDelay(pdMS_TO_TICKS(RECOVERY_INTERVAL_MS));
            health_monitor_record_recovery(MODULE_MQ135);
        }
        else
        {
            health_monitor_set_state(MODULE_MQ135, MODULE_DEGRADED);
            vTaskDelay(pdMS_TO_TICKS(ANALOG_SAMPLE_INTERVAL_MS));
        }
    }
}

static void mq4_task(void *arg)
{
    (void)arg;
    uint32_t consecutive_errors = 0;
    int64_t start_ms = esp_timer_get_time() / 1000;

    health_monitor_set_state(MODULE_MQ4, MODULE_INITIALIZING);

    while (1)
    {
        if (!mq4_is_initialized())
        {
            esp_err_t ret = mq4_init();
            if (ret != ESP_OK)
            {
                mq_sensor_data_t inv = {0};
                data_manager_set_mq4(&inv);
                health_monitor_report_error(MODULE_MQ4, ret);
                health_monitor_set_state(MODULE_MQ4, MODULE_OFFLINE);
                vTaskDelay(pdMS_TO_TICKS(RECOVERY_INTERVAL_MS));
                health_monitor_record_recovery(MODULE_MQ4);
                continue;
            }
        }

        mq_reading_t reading = {0};
        esp_err_t ret = mq4_read(&reading);

        if (ret == ESP_OK)
        {
            int64_t now_ms = esp_timer_get_time() / 1000;
            mq_sensor_data_t data = {
                .raw_adc = reading.raw_adc,
                .pin_mv = reading.pin_mv,
                .sensor_mv = reading.sensor_mv,
                .ratio = reading.ratio,
                .warmed_up = ((now_ms - start_ms) >= MQ_WARMUP_TIME_MS),
                .timestamp_ms = now_ms,
                .valid = true,
            };

            if (data_manager_set_mq4(&data) == ESP_OK)
            {
                consecutive_errors = 0;
                health_monitor_set_state(MODULE_MQ4, MODULE_RUNNING);
                error_manager_clear(MODULE_MQ4);
                health_monitor_heartbeat(MODULE_MQ4);
                vTaskDelay(pdMS_TO_TICKS(ANALOG_SAMPLE_INTERVAL_MS));
                continue;
            }
        }

        if (consecutive_errors < MAX_CONSECUTIVE_ERRORS)
        {
            consecutive_errors++;
        }

        mq_sensor_data_t inv = {0};
        data_manager_set_mq4(&inv);
        health_monitor_report_error(MODULE_MQ4, ret);

        if (consecutive_errors >= MAX_CONSECUTIVE_ERRORS)
        {
            health_monitor_set_state(MODULE_MQ4, MODULE_OFFLINE);
            vTaskDelay(pdMS_TO_TICKS(RECOVERY_INTERVAL_MS));
            health_monitor_record_recovery(MODULE_MQ4);
        }
        else
        {
            health_monitor_set_state(MODULE_MQ4, MODULE_DEGRADED);
            vTaskDelay(pdMS_TO_TICKS(ANALOG_SAMPLE_INTERVAL_MS));
        }
    }
}

static void soil_task(void *arg)
{
    (void)arg;
    uint32_t consecutive_errors = 0;

    health_monitor_set_state(MODULE_SOIL, MODULE_INITIALIZING);

    while (1)
    {
        if (!soil_moisture_is_initialized())
        {
            esp_err_t ret = soil_moisture_init();
            if (ret != ESP_OK)
            {
                soil_data_t inv = {0};
                data_manager_set_soil(&inv);
                health_monitor_report_error(MODULE_SOIL, ret);
                health_monitor_set_state(MODULE_SOIL, MODULE_OFFLINE);
                vTaskDelay(pdMS_TO_TICKS(RECOVERY_INTERVAL_MS));
                health_monitor_record_recovery(MODULE_SOIL);
                continue;
            }
        }

        soil_reading_t reading = {0};
        esp_err_t ret = soil_moisture_read(&reading);

        if (ret == ESP_OK)
        {
            soil_data_t data = {
                .raw_adc = reading.raw_adc,
                .voltage_mv = reading.voltage_mv,
                .moisture_pct = reading.moisture_pct,
                .timestamp_ms = esp_timer_get_time() / 1000,
                .valid = true,
            };

            if (data_manager_set_soil(&data) == ESP_OK)
            {
                consecutive_errors = 0;
                health_monitor_set_state(MODULE_SOIL, MODULE_RUNNING);
                error_manager_clear(MODULE_SOIL);
                health_monitor_heartbeat(MODULE_SOIL);
                vTaskDelay(pdMS_TO_TICKS(ANALOG_SAMPLE_INTERVAL_MS));
                continue;
            }
        }

        if (consecutive_errors < MAX_CONSECUTIVE_ERRORS)
        {
            consecutive_errors++;
        }

        soil_data_t inv = {0};
        data_manager_set_soil(&inv);
        health_monitor_report_error(MODULE_SOIL, ret);

        if (consecutive_errors >= MAX_CONSECUTIVE_ERRORS)
        {
            health_monitor_set_state(MODULE_SOIL, MODULE_OFFLINE);
            vTaskDelay(pdMS_TO_TICKS(RECOVERY_INTERVAL_MS));
            health_monitor_record_recovery(MODULE_SOIL);
        }
        else
        {
            health_monitor_set_state(MODULE_SOIL, MODULE_DEGRADED);
            vTaskDelay(pdMS_TO_TICKS(ANALOG_SAMPLE_INTERVAL_MS));
        }
    }
}

esp_err_t analog_services_start(void)
{
    BaseType_t r1 = pdPASS, r2 = pdPASS, r3 = pdPASS;

    if (mq135_task_handle == NULL)
    {
        r1 = xTaskCreatePinnedToCore(
            mq135_task, "mq135_task", ANALOG_TASK_STACK_SIZE,
            NULL, ANALOG_TASK_PRIORITY, &mq135_task_handle, ANALOG_TASK_CORE
        );
    }

    if (mq4_task_handle == NULL)
    {
        r2 = xTaskCreatePinnedToCore(
            mq4_task, "mq4_task", ANALOG_TASK_STACK_SIZE,
            NULL, ANALOG_TASK_PRIORITY, &mq4_task_handle, ANALOG_TASK_CORE
        );
    }

    if (soil_task_handle == NULL)
    {
        r3 = xTaskCreatePinnedToCore(
            soil_task, "soil_task", ANALOG_TASK_STACK_SIZE,
            NULL, ANALOG_TASK_PRIORITY, &soil_task_handle, ANALOG_TASK_CORE
        );
    }

    if (r1 != pdPASS || r2 != pdPASS || r3 != pdPASS)
    {
        ESP_LOGE(TAG, "Failed to create one or more analog sensor tasks");
        return ESP_ERR_NO_MEM;
    }

    return ESP_OK;
}

