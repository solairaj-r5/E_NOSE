#ifndef OTA_SERVICE_H
#define OTA_SERVICE_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* =====================================================
 * OTA SERVER CONFIGURATION (E-NOSE)
 * ===================================================== */
#define OTA_REPO_BASE_URL \
    "https://raw.githubusercontent.com/solairaj-r5/E_NOSE/refs/heads/main"

#define OTA_MANIFEST_URL \
    OTA_REPO_BASE_URL "/version.json"

#define OTA_ALLOWED_URL_PREFIX \
    OTA_REPO_BASE_URL "/firmware/"

#define OTA_DEVICE_NAME             "E-NOSE"
#define OTA_PROJECT_NAME            "E_NOSE"
#define OTA_CHIP_NAME               "esp32s3"

#define OTA_SERVICE_URL_MAX_SIZE    512
#define OTA_VERSION_MAX_SIZE        32
#define OTA_RELEASE_NOTES_MAX_SIZE  256
#define OTA_SHA256_MAX_SIZE         65
#define OTA_MANIFEST_MAX_SIZE       4096
#define OTA_MESSAGE_MAX_SIZE        160

/* Match 3 MB (0x300000) ota_0 / ota_1 partition capacity */
#define OTA_MAX_FIRMWARE_SIZE       (3U * 1024U * 1024U)

/* =====================================================
 * OTA SERVICE STATES
 * ===================================================== */
typedef enum
{
    OTA_SERVICE_IDLE = 0,
    OTA_SERVICE_CONNECTING,
    OTA_SERVICE_DOWNLOADING,
    OTA_SERVICE_VERIFYING,
    OTA_SERVICE_SUCCESS,
    OTA_SERVICE_FAILED,
    OTA_SERVICE_CHECKING,
    OTA_SERVICE_UPDATE_AVAILABLE,
    OTA_SERVICE_UP_TO_DATE
} ota_service_state_t;

/* =====================================================
 * FIRMWARE INFORMATION (GitHub version.json)
 * ===================================================== */
typedef struct
{
    bool valid;
    bool update_available;
    char version[OTA_VERSION_MAX_SIZE];
    char firmware_url[OTA_SERVICE_URL_MAX_SIZE];
    uint32_t size;
    char sha256[OTA_SHA256_MAX_SIZE];
    char release_notes[OTA_RELEASE_NOTES_MAX_SIZE];
} ota_firmware_info_t;

/* =====================================================
 * OTA SERVICE STATUS
 * ===================================================== */
typedef struct
{
    ota_service_state_t state;
    bool running;
    int32_t bytes_downloaded;
    int32_t total_bytes;
    uint8_t progress;
    esp_err_t last_error;
    bool update_available;
    char current_version[OTA_VERSION_MAX_SIZE];
    char latest_version[OTA_VERSION_MAX_SIZE];
    char release_notes[OTA_RELEASE_NOTES_MAX_SIZE];
    char message[OTA_MESSAGE_MAX_SIZE];
} ota_service_status_t;

esp_err_t ota_service_init(void);
esp_err_t ota_service_check_for_update(void);
bool ota_service_is_update_available(void);
esp_err_t ota_service_get_current_version(char *version, size_t version_size);
esp_err_t ota_service_get_firmware_info(ota_firmware_info_t *info);
esp_err_t ota_service_install_update(void);
esp_err_t ota_service_start(const char *url);
esp_err_t ota_service_get_status(ota_service_status_t *status);
bool ota_service_is_running(void);
esp_err_t ota_service_confirm_boot(void);
esp_err_t ota_service_rollback(void);

#ifdef __cplusplus
}
#endif

#endif /* OTA_SERVICE_H */

