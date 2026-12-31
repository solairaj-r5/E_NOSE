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

static bool s_cached_rs_valid = false;
static uint16_t s_cached_rs1_raw = 0;
static uint16_t s_cached_rs4_raw = 0;
static float s_cached_rs4_ohms = 0.0f;

static void reset_cached_rs(void)
{
    s_cached_rs_valid = false;
    s_cached_rs1_raw = 0;
    s_cached_rs4_raw = 0;
    s_cached_rs4_ohms = 0.0f;
}

static void invalidate_data(void)
{
    reset_cached_rs();
    ens160_data_t data = {0};
    data.valid = false;
    data_manager_set_ens160(&data);
}

static void ens160_task(void *arg)
{
    (void)arg;
    uint32_t consecutive_errors = 0;
    uint8_t last_logged_validity = 0xFF;

    if (!bios_is_feature_enabled(BIOS_FEAT_ENS160))
    {
        ESP_LOGW(TAG, "ENS160 disabled by BIOS feature gate; terminating task");
        invalidate_data();
        health_monitor_set_state(MODULE_ENS160, MODULE_OFFLINE);
        task_handle = NULL;
        vTaskDelete(NULL);
        return;
    }

    ESP_LOGI(TAG, "ENS160 task started on Core %d", xPortGetCoreID());
    health_monitor_set_state(MODULE_ENS160, MODULE_INITIALIZING);

    while (1)
    {
        if (!ens160_is_initialized())
        {
            last_logged_validity = 0xFF;
            esp_err_t ret = ens160_init();
            if (ret != ESP_OK)
            {
                invalidate_data();
                health_monitor_report_error(MODULE_ENS160, ret);
                ens160_deinit();
                health_monitor_set_state(MODULE_ENS160, MODULE_OFFLINE);
                vTaskDelay(pdMS_TO_TICKS(RECOVERY_INTERVAL_MS));
                health_monitor_record_recovery(MODULE_ENS160);
                continue;
            }

            health_monitor_set_state(MODULE_ENS160, MODULE_RUNNING);
            error_manager_clear(MODULE_ENS160);
            health_monitor_heartbeat(MODULE_ENS160);
            ESP_LOGI(TAG, "ENS160 service running");

            /* Allow first 1 Hz measurement cycle to complete after entering STANDARD mode */
            vTaskDelay(pdMS_TO_TICKS(ENS160_SAMPLE_INTERVAL_MS));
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
            consecutive_errors = 0;
            health_monitor_set_state(MODULE_ENS160, MODULE_RUNNING);
            error_manager_clear(MODULE_ENS160);
            health_monitor_heartbeat(MODULE_ENS160);

            if (reading.raw_rs_available)
            {
                s_cached_rs_valid = true;
                s_cached_rs1_raw = reading.rs1_raw;
                s_cached_rs4_raw = reading.rs4_raw;
                s_cached_rs4_ohms = reading.rs4_ohms;
            }

            int64_t now_ms = esp_timer_get_time() / 1000;

            if (reading.data_ready)
            {
                bool output_valid = (reading.validity == 0 || reading.validity == 1);

                ens160_data_t data = {
                    .aqi = output_valid ? reading.aqi : 0,
                    .tvoc_ppb = output_valid ? reading.tvoc_ppb : 0,
                    .eco2_ppm = output_valid ? reading.eco2_ppm : 0,
                    .validity = reading.validity,
                    .opmode = reading.opmode,
                    .raw_rs_available = s_cached_rs_valid,
                    .rs1_raw = s_cached_rs1_raw,
                    .rs4_raw = s_cached_rs4_raw,
                    .rs4_ohms = s_cached_rs4_ohms,
                    .timestamp_ms = now_ms,
                    .valid = output_valid,
                };

                data_manager_set_ens160(&data);

                if (output_valid)
                {
                    last_logged_validity = reading.validity;
                    ESP_LOGI(TAG, "AQI: %u | TVOC: %u ppb | eCO2: %u ppm | Validity: %u | Mode: 0x%02X",
                             reading.aqi, reading.tvoc_ppb, reading.eco2_ppm,
                             reading.validity, reading.opmode);
                }
                else if (reading.validity != last_logged_validity)
                {
                    last_logged_validity = reading.validity;
                    ESP_LOGI(TAG, "ENS160 waiting for valid output (validity=%u, mode=0x%02X)",
                             reading.validity, reading.opmode);
                }
            }
            else
            {
                /* No new sample on this tick: preserve fresh reading if within stale window,
                 * while keeping diagnostics (opmode, validity, RS1/RS4) up to date. */
                ens160_data_t current = {0};
                data_manager_get_ens160(&current);

                bool still_fresh = current.valid &&
                                   (current.timestamp_ms > 0) &&
                                   ((now_ms - current.timestamp_ms) <= ENS160_STALE_TIMEOUT_MS);

                if (!still_fresh)
                {
                    current.aqi = 0;
                    current.tvoc_ppb = 0;
                    current.eco2_ppm = 0;
                    current.valid = false;
                }

                current.validity = reading.validity;
                current.opmode = reading.opmode;
                current.raw_rs_available = s_cached_rs_valid;
                current.rs1_raw = s_cached_rs1_raw;
                current.rs4_raw = s_cached_rs4_raw;
                current.rs4_ohms = s_cached_rs4_ohms;
                data_manager_set_ens160(&current);
            }

            vTaskDelay(pdMS_TO_TICKS(ENS160_SAMPLE_INTERVAL_MS));
            continue;
        }

        if (consecutive_errors < MAX_CONSECUTIVE_ERRORS)
        {
            consecutive_errors++;
        }

        invalidate_data();
        health_monitor_report_error(MODULE_ENS160, ret);
        ESP_LOGW(TAG, "ENS160 read failed (%lu/%d): %s",
                 (unsigned long)consecutive_errors,
                 MAX_CONSECUTIVE_ERRORS,
                 esp_err_to_name(ret));

        if (consecutive_errors >= MAX_CONSECUTIVE_ERRORS)
        {
            ens160_deinit();
            health_monitor_set_state(MODULE_ENS160, MODULE_OFFLINE);
            vTaskDelay(pdMS_TO_TICKS(RECOVERY_INTERVAL_MS));
            health_monitor_record_recovery(MODULE_ENS160);
        }
        else
        {
            health_monitor_set_state(MODULE_ENS160, MODULE_DEGRADED);
            health_monitor_heartbeat(MODULE_ENS160);
            vTaskDelay(pdMS_TO_TICKS(ENS160_SAMPLE_INTERVAL_MS));
        }
    }
}

esp_err_t ens160_service_start(void)
{
    if (!bios_is_feature_enabled(BIOS_FEAT_ENS160))
    {
        ESP_LOGW(TAG, "ENS160 disabled in BIOS; skipping service start");
        health_monitor_set_state(MODULE_ENS160, MODULE_OFFLINE);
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
