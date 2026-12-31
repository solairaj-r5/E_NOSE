#include "ens160_service.h"
#include "ens160.h"
#include "bios_config.h"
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
    bool has_valid_data = false;

    if (!bios_is_feature_enabled(BIOS_FEAT_ENS160))
    {
        ESP_LOGW(TAG, "ENS160 disabled by BIOS feature gate");

        invalidate_data();

        health_monitor_set_state(
            MODULE_ENS160,
            MODULE_OFFLINE
        );

        task_handle = NULL;
        vTaskDelete(NULL);
        return;
    }

    ESP_LOGI(TAG, "Sensor task started on Core %d",
             xPortGetCoreID());

    health_monitor_set_state(
        MODULE_ENS160,
        MODULE_INITIALIZING
    );

    while (1)
    {
        if (!ens160_is_initialized())
        {
            esp_err_t ret = ens160_init();

            if (ret != ESP_OK)
            {
                invalidate_data();
                has_valid_data = false;

                health_monitor_report_error(MODULE_ENS160, ret);

                health_monitor_set_state(
                    MODULE_ENS160,
                    MODULE_OFFLINE
                );

                ESP_LOGW(TAG, "Initialization failed: %s",
                         esp_err_to_name(ret));

                vTaskDelay(
                    pdMS_TO_TICKS(RECOVERY_INTERVAL_MS)
                );

                health_monitor_record_recovery(MODULE_ENS160);

                continue;
            }

            consecutive_errors = 0;
            has_valid_data = false;

            health_monitor_set_state(
                MODULE_ENS160,
                MODULE_INITIALIZING
            );

            ESP_LOGI(TAG, "Waiting for ENS160 measurements");
        }

        ens160_reading_t reading = {0};

        esp_err_t ret = ens160_read(&reading);

        if (ret == ESP_OK)
        {
            ens160_data_t data = {
                .aqi = reading.aqi,
                .tvoc_ppb = reading.tvoc_ppb,
                .eco2_ppm = reading.eco2_ppm,

                /* Operating diagnostics */
                .opmode = reading.opmode,
                .validity = reading.validity,

                /* Resistance diagnostics */
                .raw_rs_available = reading.raw_rs_available,
                .rs1_raw = reading.rs1_raw,
                .rs4_ohms = reading.rs4_ohms,

                .timestamp_ms = esp_timer_get_time() / 1000,
                .valid = true
            };

            ret = data_manager_set_ens160(&data);

            if (ret == ESP_OK)
            {
                has_valid_data = true;
                consecutive_errors = 0;

                health_monitor_set_state(
                    MODULE_ENS160,
                    MODULE_RUNNING
                );

                error_manager_clear(MODULE_ENS160);

                health_monitor_heartbeat(MODULE_ENS160);

                ESP_LOGI(
                    TAG,
                    "AQI: %u | TVOC: %u ppb | eCO2: %u ppm | OPMODE: 0x%02X | Validity: %u",
                    reading.aqi,
                    reading.tvoc_ppb,
                    reading.eco2_ppm,
                    reading.opmode,
                    reading.validity
                );

                vTaskDelay(
                    pdMS_TO_TICKS(ENS160_SAMPLE_INTERVAL_MS)
                );

                continue;
            }
        }

        /*
         * Invalid state means warm-up, startup or no new data.
         * Publish live diagnostics while keeping valid = false until
         * normal calibrated outputs are ready.
         */
        if (ret == ESP_ERR_INVALID_STATE)
        {
            if (!has_valid_data || reading.validity != 0)
            {
                has_valid_data = false;

                ens160_data_t diag_data = {
                    .aqi = 0,
                    .tvoc_ppb = 0,
                    .eco2_ppm = 0,

                    /* Operating diagnostics */
                    .opmode = reading.opmode,
                    .validity = reading.validity,

                    /* Resistance diagnostics not yet enabled */
                    .raw_rs_available = false,
                    .rs1_raw = 0,
                    .rs4_ohms = 0.0f,

                    .timestamp_ms = esp_timer_get_time() / 1000,
                    .valid = false
                };

                data_manager_set_ens160(&diag_data);

                health_monitor_set_state(
                    MODULE_ENS160,
                    MODULE_INITIALIZING
                );
            }

            health_monitor_heartbeat(MODULE_ENS160);

            vTaskDelay(
                pdMS_TO_TICKS(ENS160_SAMPLE_INTERVAL_MS)
            );

            continue;
        }

        if (consecutive_errors < MAX_CONSECUTIVE_ERRORS)
        {
            consecutive_errors++;
        }

        invalidate_data();
        has_valid_data = false;

        health_monitor_report_error(MODULE_ENS160, ret);

        ESP_LOGW(
            TAG,
            "Measurement failed (%lu/%d): %s",
            (unsigned long)consecutive_errors,
            MAX_CONSECUTIVE_ERRORS,
            esp_err_to_name(ret)
        );

        if (consecutive_errors >= MAX_CONSECUTIVE_ERRORS)
        {
            ens160_deinit();

            health_monitor_set_state(
                MODULE_ENS160,
                MODULE_OFFLINE
            );

            vTaskDelay(
                pdMS_TO_TICKS(RECOVERY_INTERVAL_MS)
            );

            health_monitor_record_recovery(MODULE_ENS160);
        }
        else
        {
            health_monitor_set_state(
                MODULE_ENS160,
                MODULE_DEGRADED
            );

            health_monitor_heartbeat(MODULE_ENS160);

            vTaskDelay(
                pdMS_TO_TICKS(ENS160_SAMPLE_INTERVAL_MS)
            );
        }
    }
}

esp_err_t ens160_service_start(void)
{
    if (!bios_is_feature_enabled(BIOS_FEAT_ENS160))
    {
        ESP_LOGW(TAG, "ENS160 disabled in BIOS; skipping service start");

        health_monitor_set_state(
            MODULE_ENS160,
            MODULE_OFFLINE
        );

        return ESP_ERR_NOT_SUPPORTED;
    }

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

    if (result != pdPASS)
    {
        task_handle = NULL;
        return ESP_ERR_NO_MEM;
    }

    return ESP_OK;
}
