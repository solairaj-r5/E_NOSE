#include "ota_lock.h"
#include <stdatomic.h>
#include "esp_log.h"

static const char *TAG = "OTA_LOCK";
static atomic_int s_owner = ATOMIC_VAR_INIT(OTA_LOCK_OWNER_NONE);

static bool ota_lock_owner_valid(ota_lock_owner_t owner)
{
    return owner == OTA_LOCK_OWNER_WIFI ||
           owner == OTA_LOCK_OWNER_SYSTEM;
}

static const char *ota_lock_owner_name(ota_lock_owner_t owner)
{
    switch (owner) {
        case OTA_LOCK_OWNER_WIFI:
            return "Wi-Fi OTA";
        case OTA_LOCK_OWNER_SYSTEM:
            return "System OTA";
        case OTA_LOCK_OWNER_NONE:
        default:
            return "NONE";
    }
}

esp_err_t ota_lock_acquire(ota_lock_owner_t owner)
{
    if (!ota_lock_owner_valid(owner)) {
        return ESP_ERR_INVALID_ARG;
    }

    int expected = OTA_LOCK_OWNER_NONE;
    if (!atomic_compare_exchange_strong(&s_owner, &expected, (int)owner)) {
        ESP_LOGW(TAG, "%s blocked; lock owned by %s",
                 ota_lock_owner_name(owner),
                 ota_lock_owner_name((ota_lock_owner_t)expected));
        return ESP_ERR_INVALID_STATE;
    }

    ESP_LOGI(TAG, "Lock acquired by %s", ota_lock_owner_name(owner));
    return ESP_OK;
}

esp_err_t ota_lock_release(ota_lock_owner_t owner)
{
    if (!ota_lock_owner_valid(owner)) {
        return ESP_ERR_INVALID_ARG;
    }

    int expected = (int)owner;
    if (!atomic_compare_exchange_strong(&s_owner, &expected, OTA_LOCK_OWNER_NONE)) {
        ESP_LOGW(TAG, "%s cannot release lock owned by %s",
                 ota_lock_owner_name(owner),
                 ota_lock_owner_name((ota_lock_owner_t)expected));
        return ESP_ERR_INVALID_STATE;
    }

    ESP_LOGI(TAG, "Lock released by %s", ota_lock_owner_name(owner));
    return ESP_OK;
}

ota_lock_owner_t ota_lock_get_owner(void)
{
    return (ota_lock_owner_t)atomic_load(&s_owner);
}

bool ota_lock_is_locked(void)
{
    return ota_lock_get_owner() != OTA_LOCK_OWNER_NONE;
}
