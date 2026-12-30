#ifndef MODULE_MANAGER_H
#define MODULE_MANAGER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "module_abi.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MODULE_STORAGE_MOUNT_POINT  "/storage"
#define MODULE_ACTIVE_DIR           "/storage/mod"
#define MODULE_STAGING_DIR          "/storage/stg"
#define MODULE_BACKUP_DIR           "/storage/bak"
#define MODULE_MAX_SLOTS            8

typedef struct
{
    bool loaded;
    bool running;
    char id[20];
    char name[32];
    char version[16];
    module_id_t health_id;
    bios_feature_id_t bios_gate_id;
    module_state_t state;
} enose_module_info_t;

esp_err_t module_manager_init(void);
esp_err_t module_manager_discover_and_start_all(void);
bool module_manager_is_dynamic_active(module_id_t health_id);
esp_err_t module_manager_get_installed_version(const char *id, char *out_ver, size_t max_len);
esp_err_t module_manager_install_staged(const char *id, const char *staged_elf_path, const char *staged_json_path);
size_t module_manager_get_active_count(void);
esp_err_t module_manager_get_info_by_index(size_t index, enose_module_info_t *out_info);

#ifdef __cplusplus
}
#endif

#endif /* MODULE_MANAGER_H */
