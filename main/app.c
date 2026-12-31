#include "app.h"

#include "app_config.h"
#include "esp_app_desc.h"
#include "board_config.h"
#include "bios_config.h"
#include "wifi_service.h"
#include "ota_service.h"
#include "module_manager.h"
#include "module_ota_service.h"

#include "system_manager.h"
#include "health_monitor.h"
#include "error_manager.h"

#include "hal_i2c.h"
#include "hal_spi.h"
#include "hal_adc.h"
#include "display.h"
#include "touch.h"
#include "ui_service.h"
#include "data_manager.h"

#include "bmp280_service.h"
#include "ens160_service.h"
#include "dht11_service.h"

#include "analog_service.h"
#include "analog_sensors.h"

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "APP";
static bool s_bios_setup_active = false;

static esp_err_t bios_init_i2c(void)
{
    ESP_LOGI(TAG, "[BIOS] Initializing I2C HAL");
    health_monitor_set_state(MODULE_I2C, MODULE_INITIALIZING);
    esp_err_t ret = hal_i2c_init();
    if (ret != ESP_OK)
    {
        health_monitor_report_error(MODULE_I2C, ret);
        health_monitor_set_state(MODULE_I2C, MODULE_FAILED);
        return ret;
    }
    health_monitor_set_state(MODULE_I2C, MODULE_RUNNING);
    error_manager_clear(MODULE_I2C);
    if (hal_i2c_probe(BOARD_EXPANDER_ADDR) == ESP_OK)
    {
        bios_set_io_expander_detected(true);
        ESP_LOGI(TAG, "[BIOS] I/O expander detected at 0x%02X", (unsigned int)BOARD_EXPANDER_ADDR);
    }
    else
    {
        bios_set_io_expander_detected(false);
    }
    return ESP_OK;
}

static esp_err_t bios_init_spi(void)
{
    ESP_LOGI(TAG, "[BIOS] Initializing SPI HAL");
    health_monitor_set_state(MODULE_SPI, MODULE_INITIALIZING);
    esp_err_t ret = hal_spi_init();
    if (ret != ESP_OK)
    {
        health_monitor_report_error(MODULE_SPI, ret);
        health_monitor_set_state(MODULE_SPI, MODULE_FAILED);
        return ret;
    }
    health_monitor_set_state(MODULE_SPI, MODULE_RUNNING);
    error_manager_clear(MODULE_SPI);
    return ESP_OK;
}

static esp_err_t bios_init_adc(void)
{
    ESP_LOGI(TAG, "[BIOS] Initializing ADC HAL");
    health_monitor_set_state(MODULE_ADC, MODULE_INITIALIZING);
    esp_err_t ret = hal_adc_init();
    if (ret != ESP_OK)
    {
        health_monitor_report_error(MODULE_ADC, ret);
        health_monitor_set_state(MODULE_ADC, MODULE_FAILED);
        return ret;
    }
    health_monitor_set_state(MODULE_ADC, MODULE_RUNNING);
    error_manager_clear(MODULE_ADC);
    return ESP_OK;
}

static esp_err_t bios_init_display(void)
{
    health_monitor_set_state(MODULE_DISPLAY, MODULE_INITIALIZING);
    esp_err_t ret = display_init();
    if (ret == ESP_OK)
    {
        ret = display_fill_color(DISPLAY_COLOR_BLACK);
    }
    if (ret != ESP_OK)
    {
        health_monitor_report_error(MODULE_DISPLAY, ret);
        health_monitor_set_state(MODULE_DISPLAY, MODULE_FAILED);
        return ret;
    }
    health_monitor_set_state(MODULE_DISPLAY, MODULE_RUNNING);
    error_manager_clear(MODULE_DISPLAY);
    return ESP_OK;
}

static esp_err_t bios_init_touch(void)
{
    health_monitor_set_state(MODULE_TOUCH, MODULE_INITIALIZING);
    esp_err_t ret = touch_init();
    if (ret != ESP_OK)
    {
        health_monitor_report_error(MODULE_TOUCH, ret);
        health_monitor_set_state(MODULE_TOUCH, MODULE_FAILED);
        return ret;
    }
    health_monitor_set_state(MODULE_TOUCH, MODULE_RUNNING);
    error_manager_clear(MODULE_TOUCH);
    return ESP_OK;
}

static void os_start_enabled_services(void)
{
    if (bios_is_feature_enabled(BIOS_FEAT_BMP280))
    {
        bmp280_service_start();
    }
    else
    {
        ESP_LOGW(TAG, "[BIOS GATE] BMP280 locked out by BIOS configuration");
        health_monitor_set_state(MODULE_BMP280, MODULE_OFFLINE);
    }

    if (bios_is_feature_enabled(BIOS_FEAT_ENS160))
    {
        ens160_service_start();
    }
    else
    {
        ESP_LOGW(TAG, "[BIOS GATE] ENS160 locked out by BIOS configuration");
        health_monitor_set_state(MODULE_ENS160, MODULE_OFFLINE);
    }

    if (bios_is_feature_enabled(BIOS_FEAT_DHT11))
    {
        dht11_service_start();
    }
    else
    {
        ESP_LOGW(TAG, "[BIOS GATE] DHT11 locked out by BIOS configuration");
        health_monitor_set_state(MODULE_DHT11, MODULE_OFFLINE);
    }


    /* Analog sensors: gated individually by BIOS feature flags */
    if (bios_is_feature_enabled(BIOS_FEAT_MQ135) ||
        bios_is_feature_enabled(BIOS_FEAT_MQ4) ||
        bios_is_feature_enabled(BIOS_FEAT_SOIL))
    {
        analog_services_start();
    }
    if (!bios_is_feature_enabled(BIOS_FEAT_MQ135))
    {
        ESP_LOGW(TAG, "[BIOS GATE] MQ135 locked out by BIOS configuration");
        health_monitor_set_state(MODULE_MQ135, MODULE_OFFLINE);
    }
    if (!bios_is_feature_enabled(BIOS_FEAT_MQ4))
    {
        ESP_LOGW(TAG, "[BIOS GATE] MQ4 locked out by BIOS configuration");
        health_monitor_set_state(MODULE_MQ4, MODULE_OFFLINE);
    }
    if (!bios_is_feature_enabled(BIOS_FEAT_SOIL))
    {
        ESP_LOGW(TAG, "[BIOS GATE] Soil Moisture locked out by BIOS configuration");
        health_monitor_set_state(MODULE_SOIL, MODULE_OFFLINE);
    }

    if (wifi_service_init() == ESP_OK)
    {
        if (bios_is_feature_enabled(BIOS_FEAT_WIFI))
        {
            ESP_LOGI(TAG, "[BIOS GATE] Wi-Fi Radio ENABLED in BIOS -> Starting Wi-Fi service");
            wifi_service_set_enabled(true);
        }
        else
        {
            ESP_LOGW(TAG, "[BIOS GATE] Wi-Fi Radio DISABLED in BIOS (No RF access in OS)");
            wifi_service_set_enabled(false);
        }
    }
}

esp_err_t app_init(void)
{
    ESP_LOGI(TAG, "====================================");
    ESP_LOGI(TAG, "Application: %s v%s", APP_NAME, esp_app_get_description()->version);
    ESP_LOGI(TAG, "====================================");

    /* 1. Load persistent BIOS hardware feature table from NVS */
    ESP_ERROR_CHECK(bios_config_init());

    /* 2. Detect 1.5-second BOOT button hold to enter BIOS Setup Utility */
    s_bios_setup_active = bios_check_boot_button_hold(1500);

    return system_manager_init();
}

esp_err_t app_start(void)
{
    esp_err_t ret = system_manager_start();
    if (ret != ESP_OK)
    {
        return ret;
    }

    /* BIOS Layer always brings up core buses, screen, and touch */
    bios_init_i2c();
    bios_init_spi();
    bios_init_adc();
    bios_init_display();
    bios_init_touch();

    ui_service_init();
    ui_service_start(s_bios_setup_active);

    /* Initialize OTA metadata & confirm boot health if running from an OTA slot */
    if (ota_service_init() == ESP_OK)
    {
        ota_service_confirm_boot();
    }

    if (s_bios_setup_active)
    {
        ESP_LOGW(TAG, "Booted into BIOS SETUP UTILITY - OS services suspended");
        return ESP_OK;
    }

    /* Normal OS Boot: initialize Module Manager (SPIFFS /storage) & Module OTA */
    if (data_manager_init() == ESP_OK)
    {
        if (module_manager_init() == ESP_OK)
        {
            module_manager_discover_and_start_all();
        }
        module_ota_service_init();
        os_start_enabled_services();
    }

    system_manager_update_state();
    system_manager_print_status();
    return ESP_OK;
}

void app_run(void)
{
    uint32_t status_counter = 0;

    while (system_manager_is_operational())
    {
        if (!s_bios_setup_active)
        {
            system_manager_update_state();
            status_counter++;

            if (status_counter >= 10)
            {
                system_manager_print_status();
                status_counter = 0;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

bool app_is_running(void)
{
    return system_manager_is_operational();
}




