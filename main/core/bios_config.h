#ifndef BIOS_CONFIG_H
#define BIOS_CONFIG_H

#include <stdbool.h>
#include <stddef.h>
#include "esp_err.h"

typedef enum
{
    BIOS_CAT_SYSTEM = 0,
    BIOS_CAT_APP
} bios_category_t;

typedef enum
{
    /* SYSTEM: Inbuilt Board Devices */
    BIOS_FEAT_WIFI = 0,
    BIOS_FEAT_BLE,
    BIOS_FEAT_TOUCH,
    BIOS_FEAT_MIC,
    BIOS_FEAT_SPEAKER,
    BIOS_FEAT_IMU,
    BIOS_FEAT_RTC,
    BIOS_FEAT_SDCARD,

    /* APP: External Sensors */
    BIOS_FEAT_BMP280,
    BIOS_FEAT_DHT11,
    BIOS_FEAT_MQ135,
    BIOS_FEAT_MQ4,
    BIOS_FEAT_SOIL,
    BIOS_FEAT_ENS160,

    BIOS_FEAT_COUNT
} bios_feature_id_t;

typedef enum
{
    BIOS_BOOT_TARGET_OTA0 = 0,
    BIOS_BOOT_TARGET_OTA1,
    BIOS_BOOT_TARGET_BIOS,
    BIOS_BOOT_TARGET_COUNT
} bios_boot_target_t;

typedef struct
{
    bios_feature_id_t id;
    bios_category_t category;
    const char *nvs_key;
    const char *name;
    const char *hw_bus;
    bool default_enabled;
    bool enabled;
} bios_feature_t;

/* Initialize NVS and load saved BIOS feature states */
esp_err_t bios_config_init(void);

/* Check if physical BOOT button (GPIO0) is long-pressed during startup */
bool bios_check_boot_button_hold(uint32_t hold_ms);

/* Query or toggle any feature */
bool bios_is_feature_enabled(bios_feature_id_t id);
void bios_set_feature_enabled(bios_feature_id_t id, bool enabled);

/* Save all current feature toggles to NVS flash */
esp_err_t bios_config_save(void);

/* Access the dynamic feature table for the BIOS Setup UI */
size_t bios_get_feature_count(void);
const bios_feature_t *bios_get_feature_by_index(size_t index);

/* Partition inspection & boot target switching (bios / ota_0 / ota_1) */
const char *bios_get_running_partition_label(void);
bios_boot_target_t bios_get_boot_target(void);
const char *bios_get_boot_target_name(bios_boot_target_t target);
bool bios_is_boot_target_bootable(bios_boot_target_t target);
esp_err_t bios_apply_boot_target(bios_boot_target_t target);

void bios_set_io_expander_detected(bool detected);
bool bios_is_io_expander_detected(void);
bool bios_is_boot_gpio_initialized(void);

void bios_set_ui_active(bool active);
bool bios_is_ui_active(void);

#endif


