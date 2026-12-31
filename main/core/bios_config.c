#include "bios_config.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "driver/gpio.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_app_format.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "BIOS_CFG";
static bool s_io_expander_detected = false;
static bool s_boot_gpio_initialized = false;
#define BIOS_NVS_NAMESPACE "enose_bios"
#define BIOS_BOOT_BTN_GPIO GPIO_NUM_0

static bios_feature_t s_features[BIOS_FEAT_COUNT] = {
    /* SYSTEM: Inbuilt Board Devices */
    { BIOS_FEAT_WIFI,    BIOS_CAT_SYSTEM, "f_wifi",   "Wi-Fi Radio",        "Internal 2.4GHz", false, false },
    { BIOS_FEAT_BLE,     BIOS_CAT_SYSTEM, "f_ble",    "Bluetooth / BLE",    "Internal BLE 5",  false, false },
    { BIOS_FEAT_TOUCH,   BIOS_CAT_SYSTEM, "f_touch",  "Touchscreen",        "SPD2010 0x53",    true,  true  },
    { BIOS_FEAT_MIC,     BIOS_CAT_SYSTEM, "f_mic",    "Microphone",         "I2S Digital Mic", false, false },
    { BIOS_FEAT_SPEAKER, BIOS_CAT_SYSTEM, "f_spk",    "Speaker Audio",      "PCM5101 DAC",     false, false },
    { BIOS_FEAT_IMU,     BIOS_CAT_SYSTEM, "f_imu",    "6-Axis IMU",         "QMI8658 0x6B",    false, false },
    { BIOS_FEAT_RTC,     BIOS_CAT_SYSTEM, "f_rtc",    "Real-Time Clock",    "PCF85063 0x51",   false, false },
    { BIOS_FEAT_SDCARD,  BIOS_CAT_SYSTEM, "f_sd",     "TF / SD Card Slot",  "SPI MicroSD",     false, false },

    /* APP: External Sensors */
    { BIOS_FEAT_BMP280,  BIOS_CAT_APP,    "f_bmp280", "BMP280 Temp/Press",  "I2C 0x76/77",     true,  true  },
    { BIOS_FEAT_DHT11,   BIOS_CAT_APP,    "f_dht11",  "DHT11 Humidity",     "GPIO 13",         true,  true  },
    { BIOS_FEAT_MQ135,   BIOS_CAT_APP,    "f_mq135",  "MQ135 Gas Sensor",   "ADC1 GPIO1",      true,  true  },
    { BIOS_FEAT_MQ4,     BIOS_CAT_APP,    "f_mq4",    "MQ4 Methane Gas",    "ADC1 GPIO3",      true,  true  },
    { BIOS_FEAT_SOIL,    BIOS_CAT_APP,    "f_soil",   "Soil Moisture",      "ADC2 GPIO12",     true,  true  },
    { BIOS_FEAT_ENS160,   BIOS_CAT_APP,    "f_ens160", "ENS160 Air Quality", "I2C 0x52",        true,  true  }
};

static const esp_partition_t *get_partition_for_target(bios_boot_target_t target)
{
    switch (target)
    {
        case BIOS_BOOT_TARGET_OTA0:
            return esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_0, NULL);
        case BIOS_BOOT_TARGET_OTA1:
            return esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_1, NULL);
        case BIOS_BOOT_TARGET_BIOS:
        default:
            return esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_FACTORY, NULL);
    }
}

esp_err_t bios_config_init(void)
{
    const esp_partition_t *running = esp_ota_get_running_partition();
    if (running != NULL)
    {
        ESP_LOGI(TAG, "Running partition: '%s' @ 0x%06lx (%lu KB)",
                 running->label,
                 (unsigned long)running->address,
                 (unsigned long)(running->size / 1024));
    }

    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND)
    {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "NVS init failed: %s", esp_err_to_name(ret));
        return ret;
    }

    nvs_handle_t handle;
    ret = nvs_open(BIOS_NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to open BIOS NVS namespace: %s", esp_err_to_name(ret));
        return ret;
    }

    for (size_t i = 0; i < BIOS_FEAT_COUNT; i++)
    {
        uint8_t val = s_features[i].default_enabled ? 1 : 0;
        esp_err_t err = nvs_get_u8(handle, s_features[i].nvs_key, &val);
        if (err == ESP_ERR_NVS_NOT_FOUND)
        {
            nvs_set_u8(handle, s_features[i].nvs_key, val);
        }
        s_features[i].enabled = (val != 0);
        ESP_LOGI(TAG, "[BIOS %-6s] %-18s (%-15s) -> %s",
                 s_features[i].category == BIOS_CAT_SYSTEM ? "SYSTEM" : "APP",
                 s_features[i].name,
                 s_features[i].hw_bus,
                 s_features[i].enabled ? "ENABLED" : "DISABLED");
    }

    nvs_commit(handle);
    nvs_close(handle);
    return ESP_OK;
}

bool bios_check_boot_button_hold(uint32_t hold_ms)
{
    gpio_config_t io_conf = {
        .pin_bit_mask = (1ULL << BIOS_BOOT_BTN_GPIO),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE
    };
    if (gpio_config(&io_conf) == ESP_OK) { s_boot_gpio_initialized = true; }

    if (gpio_get_level(BIOS_BOOT_BTN_GPIO) != 0)
    {
        return false;
    }

    uint32_t elapsed = 0;
    const uint32_t step_ms = 50;
    while (elapsed < hold_ms)
    {
        vTaskDelay(pdMS_TO_TICKS(step_ms));
        if (gpio_get_level(BIOS_BOOT_BTN_GPIO) != 0)
        {
            return false;
        }
        elapsed += step_ms;
    }

    return true;
}

bool bios_is_feature_enabled(bios_feature_id_t id)
{
    if (id >= BIOS_FEAT_COUNT)
    {
        return false;
    }
    return s_features[id].enabled;
}

void bios_set_feature_enabled(bios_feature_id_t id, bool enabled)
{
    if (id < BIOS_FEAT_COUNT)
    {
        s_features[id].enabled = enabled;
    }
}

esp_err_t bios_config_save(void)
{
    nvs_handle_t handle;
    esp_err_t ret = nvs_open(BIOS_NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (ret != ESP_OK)
    {
        return ret;
    }

    for (size_t i = 0; i < BIOS_FEAT_COUNT; i++)
    {
        uint8_t val = s_features[i].enabled ? 1 : 0;
        nvs_set_u8(handle, s_features[i].nvs_key, val);
    }

    ret = nvs_commit(handle);
    nvs_close(handle);
    ESP_LOGI(TAG, "BIOS configuration saved to NVS flash");
    return ret;
}

size_t bios_get_feature_count(void)
{
    return BIOS_FEAT_COUNT;
}

const bios_feature_t *bios_get_feature_by_index(size_t index)
{
    if (index >= BIOS_FEAT_COUNT)
    {
        return NULL;
    }
    return &s_features[index];
}

const char *bios_get_running_partition_label(void)
{
    const esp_partition_t *running = esp_ota_get_running_partition();
    return (running != NULL) ? running->label : "unknown";
}

bios_boot_target_t bios_get_boot_target(void)
{
    const esp_partition_t *boot_part = esp_ota_get_boot_partition();
    if (boot_part == NULL)
    {
        return BIOS_BOOT_TARGET_BIOS;
    }
    if (boot_part->subtype == ESP_PARTITION_SUBTYPE_APP_OTA_0)
    {
        return BIOS_BOOT_TARGET_OTA0;
    }
    if (boot_part->subtype == ESP_PARTITION_SUBTYPE_APP_OTA_1)
    {
        return BIOS_BOOT_TARGET_OTA1;
    }
    return BIOS_BOOT_TARGET_BIOS;
}

const char *bios_get_boot_target_name(bios_boot_target_t target)
{
    switch (target)
    {
        case BIOS_BOOT_TARGET_OTA0: return "OS: ota_0 (Slot A)";
        case BIOS_BOOT_TARGET_OTA1: return "OS: ota_1 (Slot B)";
        case BIOS_BOOT_TARGET_BIOS:
        default:                    return "BIOS: factory";
    }
}

bool bios_is_boot_target_bootable(bios_boot_target_t target)
{
    const esp_partition_t *part = get_partition_for_target(target);
    if (part == NULL)
    {
        return false;
    }
    esp_app_desc_t desc;
    return (esp_ota_get_partition_description(part, &desc) == ESP_OK);
}

esp_err_t bios_apply_boot_target(bios_boot_target_t target)
{
    const esp_partition_t *part = get_partition_for_target(target);
    if (part == NULL)
    {
        return ESP_ERR_NOT_FOUND;
    }
    esp_err_t err = esp_ota_set_boot_partition(part);
    if (err == ESP_OK)
    {
        ESP_LOGW(TAG, "Next boot partition set to '%s' @ 0x%06lx",
                 part->label, (unsigned long)part->address);
    }
    else
    {
        ESP_LOGE(TAG, "Failed to select '%s': %s (slot may be empty)",
                 part->label, esp_err_to_name(err));
    }
    return err;
}

void bios_set_io_expander_detected(bool detected) { s_io_expander_detected = detected; }
bool bios_is_io_expander_detected(void) { return s_io_expander_detected; }
bool bios_is_boot_gpio_initialized(void) { return s_boot_gpio_initialized; }

static bool s_bios_ui_active = false;
void bios_set_ui_active(bool active) { s_bios_ui_active = active; }
bool bios_is_ui_active(void) { return s_bios_ui_active; }


