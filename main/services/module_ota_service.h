#ifndef MODULE_OTA_SERVICE_H
#define MODULE_OTA_SERVICE_H

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MODULE_OTA_MANIFEST_URL \
    "https://raw.githubusercontent.com/solairaj-r5/E_NOSE/refs/heads/main/modules.json"

#define MODULE_OTA_ALLOWED_PREFIX \
    "https://raw.githubusercontent.com/solairaj-r5/E_NOSE/refs/heads/main/modules/"

typedef enum
{
    MOD_OTA_IDLE = 0,
    MOD_OTA_CHECKING,
    MOD_OTA_UPDATE_AVAILABLE,
    MOD_OTA_UP_TO_DATE,
    MOD_OTA_DOWNLOADING,
    MOD_OTA_VERIFYING,
    MOD_OTA_ACTIVATING,
    MOD_OTA_SUCCESS,
    MOD_OTA_FAILED
} module_ota_state_t;

typedef struct
{
    module_ota_state_t state;
    bool running;
    bool update_available;
    uint8_t progress;
    char target_id[20];
    char target_name[32];
    char latest_version[16];
    uint32_t package_size;
    char message[128];
} module_ota_status_t;

esp_err_t module_ota_service_init(void);
esp_err_t module_ota_check_manifest(void);
esp_err_t module_ota_install_available(void);
esp_err_t module_ota_check_and_install(const char *module_id);
esp_err_t module_ota_get_status(module_ota_status_t *out_status);

#ifdef __cplusplus
}
#endif

#endif /* MODULE_OTA_SERVICE_H */
