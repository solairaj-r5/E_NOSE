#ifndef OTA_LOCK_H
#define OTA_LOCK_H

#include <stdbool.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    OTA_LOCK_OWNER_NONE = 0,
    OTA_LOCK_OWNER_WIFI,
    OTA_LOCK_OWNER_SYSTEM
} ota_lock_owner_t;

esp_err_t ota_lock_acquire(ota_lock_owner_t owner);
esp_err_t ota_lock_release(ota_lock_owner_t owner);
ota_lock_owner_t ota_lock_get_owner(void);
bool ota_lock_is_locked(void);

#ifdef __cplusplus
}
#endif

#endif /* OTA_LOCK_H */
