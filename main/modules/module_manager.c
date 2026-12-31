#include "module_manager.h"
#include "elf_loader.h"
#include "hal_i2c.h"
#include "hal_spi.h"
#include "hal_adc.h"
#include "data_manager.h"
#include "health_monitor.h"
#include "error_manager.h"
#include "bios_config.h"

#include <dirent.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "esp_spiffs.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_app_desc.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

static const char *TAG = "MOD_MGR";

typedef struct
{
    bool in_use;
    bool running;
    enose_loaded_elf_t elf;
    void *mod_ctx;
} module_slot_t;

static module_slot_t s_slots[MODULE_MAX_SLOTS];
static SemaphoreHandle_t s_mgr_mutex = NULL;
static bool s_storage_mounted = false;

static void host_log_msg(int level, const char *tag, const char *fmt, ...)
{
    char buf[192];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);

    if (level <= 1)
    {
        ESP_LOGE(tag, "%s", buf);
    }
    else if (level == 2)
    {
        ESP_LOGW(tag, "%s", buf);
    }
    else
    {
        ESP_LOGI(tag, "%s", buf);
    }
}

static int64_t host_get_time_ms(void)
{
    return esp_timer_get_time() / 1000LL;
}

static void host_delay_ms(uint32_t ms)
{
    vTaskDelay(pdMS_TO_TICKS(ms));
}

static esp_err_t host_create_task_core0(
    void (*fn)(void *),
    const char *name,
    uint32_t stack,
    void *arg,
    uint32_t prio,
    void **out_handle)
{
    TaskHandle_t handle = NULL;
    BaseType_t res = xTaskCreatePinnedToCore(fn, name, stack, arg, prio, &handle, 0);
    if (res != pdPASS)
    {
        return ESP_ERR_NO_MEM;
    }
    if (out_handle != NULL)
    {
        *out_handle = (void *)handle;
    }
    return ESP_OK;
}

static void host_delete_task(void *handle)
{
    vTaskDelete((TaskHandle_t)handle);
}

static const enose_host_api_t s_host_api = {
    .abi_version = ENOSE_MODULE_ABI_VERSION,
    .struct_size = sizeof(enose_host_api_t),

    .i2c_is_initialized = hal_i2c_is_initialized,
    .i2c_probe = hal_i2c_probe,
    .i2c_add_device = hal_i2c_add_device,
    .i2c_remove_device = hal_i2c_remove_device,
    .i2c_write = hal_i2c_write,
    .i2c_read = hal_i2c_read,
    .i2c_write_read = hal_i2c_write_read,
    .i2c_write_register = hal_i2c_write_register,
    .i2c_read_register = hal_i2c_read_register,

    .spi_is_initialized = hal_spi_is_initialized,
    .adc_is_initialized = hal_adc_is_initialized,
    .adc_configure_channel = hal_adc_configure_channel,
    .adc_read_averaged = hal_adc_read_averaged,
    .gpio_configure = gpio_config,
    .gpio_set_level = gpio_set_level,
    .gpio_get_level = gpio_get_level,

    .publish_bmp280 = data_manager_set_bmp280,
    .publish_dht11 = data_manager_set_dht11,
    .publish_mq135 = data_manager_set_mq135,
    .publish_mq4 = data_manager_set_mq4,
    .publish_soil = data_manager_set_soil,
    .publish_ens160 = data_manager_set_ens160,

    .health_set_state = health_monitor_set_state,
    .health_heartbeat = health_monitor_heartbeat,
    .health_report_error = health_monitor_report_error,
    .health_record_recovery = health_monitor_record_recovery,
    .error_clear = error_manager_clear,

    .log_msg = host_log_msg,
    .get_time_ms = host_get_time_ms,
    .delay_ms = host_delay_ms,
    .malloc_mem = malloc,
    .free_mem = free,
    .create_task_core0 = host_create_task_core0,
    .delete_task = host_delete_task
};

static bool file_exists(const char *path)
{
    struct stat st;
    return (stat(path, &st) == 0 && st.st_size > 0);
}

static esp_err_t copy_file(const char *src, const char *dst)
{
    FILE *in = fopen(src, "rb");
    if (in == NULL)
    {
        return ESP_ERR_NOT_FOUND;
    }
    FILE *out = fopen(dst, "wb");
    if (out == NULL)
    {
        fclose(in);
        return ESP_FAIL;
    }

    uint8_t buf[512];
    size_t n = 0;
    esp_err_t err = ESP_OK;

    while ((n = fread(buf, 1, sizeof(buf), in)) > 0)
    {
        if (fwrite(buf, 1, n, out) != n)
        {
            err = ESP_FAIL;
            break;
        }
    }

    fflush(out);
    fclose(out);
    fclose(in);
    return err;
}

static bool parse_ver3(const char *str, int out[3])
{
    if (str == NULL)
    {
        return false;
    }
    int a = 0, b = 0, c = 0;
    if (sscanf(str, "%d.%d.%d", &a, &b, &c) != 3)
    {
        return false;
    }
    out[0] = a;
    out[1] = b;
    out[2] = c;
    return true;
}

static bool is_app_version_compatible(const char *min_app_ver)
{
    if (min_app_ver == NULL || min_app_ver[0] == '\0')
    {
        return true;
    }
    const esp_app_desc_t *app = esp_app_get_description();
    if (app == NULL)
    {
        return true;
    }
    int cur[3] = {0}, req[3] = {0};
    if (!parse_ver3(app->version, cur) || !parse_ver3(min_app_ver, req))
    {
        return false;
    }
    for (int i = 0; i < 3; i++)
    {
        if (cur[i] > req[i]) return true;
        if (cur[i] < req[i]) return false;
    }
    return true;
}

static bool validate_hw_requirements(uint32_t mask)
{
    if ((mask & ENOSE_HW_REQ_I2C) && !hal_i2c_is_initialized())
    {
        return false;
    }
    if ((mask & ENOSE_HW_REQ_SPI) && !hal_spi_is_initialized())
    {
        return false;
    }
    if (((mask & ENOSE_HW_REQ_ADC1) || (mask & ENOSE_HW_REQ_ADC2)) && !hal_adc_is_initialized())
    {
        return false;
    }
    return true;
}

static module_slot_t *find_slot_by_id(const char *id)
{
    for (size_t i = 0; i < MODULE_MAX_SLOTS; i++)
    {
        if (s_slots[i].in_use && s_slots[i].elf.descriptor != NULL &&
            strcmp(s_slots[i].elf.descriptor->id, id) == 0)
        {
            return &s_slots[i];
        }
    }
    return NULL;
}

static module_slot_t *alloc_free_slot(void)
{
    for (size_t i = 0; i < MODULE_MAX_SLOTS; i++)
    {
        if (!s_slots[i].in_use)
        {
            memset(&s_slots[i], 0, sizeof(module_slot_t));
            return &s_slots[i];
        }
    }
    return NULL;
}

static void stop_and_unload_slot(module_slot_t *slot)
{
    if (slot == NULL || !slot->in_use)
    {
        return;
    }
    const enose_module_desc_t *desc = slot->elf.descriptor;
    if (desc != NULL)
    {
        if (slot->running && desc->stop != NULL)
        {
            desc->stop(slot->mod_ctx);
        }
        if (desc->deinit != NULL)
        {
            desc->deinit(slot->mod_ctx);
        }
    }
    enose_elf_unload(&slot->elf);
    memset(slot, 0, sizeof(*slot));
}

static esp_err_t load_and_start_from_path(const char *elf_path)
{
    enose_loaded_elf_t elf = {0};
    esp_err_t err = enose_elf_load_from_file(elf_path, &elf);
    if (err != ESP_OK)
    {
        return err;
    }

    const enose_module_desc_t *desc = elf.descriptor;
    if (!is_app_version_compatible(desc->min_app_version))
    {
        ESP_LOGE(TAG, "Module '%s' requires app >= %s", desc->id, desc->min_app_version);
        enose_elf_unload(&elf);
        return ESP_ERR_INVALID_VERSION;
    }

    if (!validate_hw_requirements(desc->hw_req_mask))
    {
        ESP_LOGE(TAG, "Module '%s' hardware requirements not satisfied (0x%02lx)",
                 desc->id, (unsigned long)desc->hw_req_mask);
        enose_elf_unload(&elf);
        return ESP_ERR_INVALID_STATE;
    }

    if (desc->bios_gate_id < BIOS_FEAT_COUNT && !bios_is_feature_enabled(desc->bios_gate_id))
    {
        ESP_LOGW(TAG, "Module '%s' disabled by BIOS feature gate", desc->id);
        health_monitor_set_state(desc->health_id, MODULE_OFFLINE);
        enose_elf_unload(&elf);
        return ESP_ERR_NOT_ALLOWED;
    }

    module_slot_t *slot = find_slot_by_id(desc->id);
    if (slot != NULL)
    {
        stop_and_unload_slot(slot);
    }
    else
    {
        slot = alloc_free_slot();
    }

    if (slot == NULL)
    {
        enose_elf_unload(&elf);
        return ESP_ERR_NO_MEM;
    }

    slot->in_use = true;
    slot->elf = elf;
    slot->mod_ctx = NULL;

    err = desc->init(&s_host_api, &slot->mod_ctx);
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "Module '%s' init failed: %s", desc->id, esp_err_to_name(err));
        stop_and_unload_slot(slot);
        return err;
    }

    err = desc->start(slot->mod_ctx);
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "Module '%s' start failed: %s", desc->id, esp_err_to_name(err));
        stop_and_unload_slot(slot);
        return err;
    }

    slot->running = true;
    ESP_LOGI(TAG, "Dynamic module '%s' v%s activated", desc->id, desc->version);
    return ESP_OK;
}

esp_err_t module_manager_init(void)
{
    if (s_mgr_mutex == NULL)
    {
        s_mgr_mutex = xSemaphoreCreateMutex();
        if (s_mgr_mutex == NULL)
        {
            return ESP_ERR_NO_MEM;
        }
    }

    if (!s_storage_mounted)
    {
        esp_vfs_spiffs_conf_t conf = {
            .base_path = MODULE_STORAGE_MOUNT_POINT,
            .partition_label = "storage",
            .max_files = 12,
            .format_if_mount_failed = true
        };
        esp_err_t ret = esp_vfs_spiffs_register(&conf);
        if (ret != ESP_OK)
        {
            ESP_LOGE(TAG, "Failed to mount SPIFFS storage partition: %s", esp_err_to_name(ret));
            return ret;
        }

        size_t total = 0, used = 0;
        if (esp_spiffs_info("storage", &total, &used) == ESP_OK)
        {
            ESP_LOGI(TAG, "SPIFFS /storage mounted: %u / %u KB used",
                     (unsigned int)(used / 1024), (unsigned int)(total / 1024));
        }
        s_storage_mounted = true;
    }

    return ESP_OK;
}

esp_err_t module_manager_discover_and_start_all(void)
{
    if (!s_storage_mounted)
    {
        return ESP_ERR_INVALID_STATE;
    }

    DIR *dir = opendir(MODULE_STORAGE_MOUNT_POINT);
    if (dir == NULL)
    {
        return ESP_OK;
    }

    struct dirent *ent = NULL;
    while ((ent = readdir(dir)) != NULL)
    {
        const char *name = ent->d_name;
        if (strncmp(name, "mod/", 4) != 0)
        {
            continue;
        }
        size_t len = strlen(name);
        if (len <= 8 || strcmp(name + len - 4, ".elf") != 0)
        {
            continue;
        }

        char full_path[272];
        snprintf(full_path, sizeof(full_path), "%s/%s", MODULE_STORAGE_MOUNT_POINT, name);

        xSemaphoreTake(s_mgr_mutex, portMAX_DELAY);
        esp_err_t err = load_and_start_from_path(full_path);
        xSemaphoreGive(s_mgr_mutex);

        if (err != ESP_OK && err != ESP_ERR_NOT_ALLOWED)
        {
            ESP_LOGW(TAG, "Failed to start installed module %s: %s", full_path, esp_err_to_name(err));
        }
    }

    closedir(dir);
    return ESP_OK;
}

bool module_manager_is_dynamic_active(module_id_t health_id)
{
    if (s_mgr_mutex == NULL)
    {
        return false;
    }
    bool active = false;
    xSemaphoreTake(s_mgr_mutex, portMAX_DELAY);
    for (size_t i = 0; i < MODULE_MAX_SLOTS; i++)
    {
        if (s_slots[i].in_use && s_slots[i].running &&
            s_slots[i].elf.descriptor != NULL &&
            s_slots[i].elf.descriptor->health_id == health_id)
        {
            active = true;
            break;
        }
    }
    xSemaphoreGive(s_mgr_mutex);
    return active;
}

esp_err_t module_manager_get_installed_version(const char *id, char *out_ver, size_t max_len)
{
    if (id == NULL || out_ver == NULL || max_len == 0 || s_mgr_mutex == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }
    xSemaphoreTake(s_mgr_mutex, portMAX_DELAY);
    module_slot_t *slot = find_slot_by_id(id);
    if (slot == NULL || slot->elf.descriptor == NULL)
    {
        xSemaphoreGive(s_mgr_mutex);
        return ESP_ERR_NOT_FOUND;
    }
    snprintf(out_ver, max_len, "%s", slot->elf.descriptor->version);
    xSemaphoreGive(s_mgr_mutex);
    return ESP_OK;
}

esp_err_t module_manager_install_staged(const char *id, const char *staged_elf_path, const char *staged_json_path)
{
    if (id == NULL || staged_elf_path == NULL || !s_storage_mounted)
    {
        return ESP_ERR_INVALID_ARG;
    }

    char active_elf[48];
    char active_json[48];
    char backup_elf[48];
    snprintf(active_elf, sizeof(active_elf), "%s/%s.elf", MODULE_ACTIVE_DIR, id);
    snprintf(active_json, sizeof(active_json), "%s/%s.jsn", MODULE_ACTIVE_DIR, id);
    snprintf(backup_elf, sizeof(backup_elf), "%s/%s.elf", MODULE_BACKUP_DIR, id);

    xSemaphoreTake(s_mgr_mutex, portMAX_DELAY);

    module_slot_t *existing = find_slot_by_id(id);
    if (existing != NULL)
    {
        stop_and_unload_slot(existing);
    }

    bool had_backup = false;
    if (file_exists(active_elf))
    {
        unlink(backup_elf);
        if (copy_file(active_elf, backup_elf) == ESP_OK)
        {
            had_backup = true;
        }
    }

    unlink(active_elf);
    esp_err_t err = copy_file(staged_elf_path, active_elf);
    if (err == ESP_OK && staged_json_path != NULL && file_exists(staged_json_path))
    {
        unlink(active_json);
        (void)copy_file(staged_json_path, active_json);
    }

    if (err == ESP_OK)
    {
        err = load_and_start_from_path(active_elf);
    }

    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "Activation of '%s' failed (%s) -> Rolling back!", id, esp_err_to_name(err));
        unlink(active_elf);
        if (had_backup && copy_file(backup_elf, active_elf) == ESP_OK)
        {
            esp_err_t rb_err = load_and_start_from_path(active_elf);
            ESP_LOGW(TAG, "Rollback of '%s' result: %s", id, esp_err_to_name(rb_err));
        }
    }

    unlink(staged_elf_path);
    if (staged_json_path != NULL)
    {
        unlink(staged_json_path);
    }

    xSemaphoreGive(s_mgr_mutex);
    return err;
}

size_t module_manager_get_active_count(void)
{
    if (s_mgr_mutex == NULL)
    {
        return 0;
    }
    size_t count = 0;
    xSemaphoreTake(s_mgr_mutex, portMAX_DELAY);
    for (size_t i = 0; i < MODULE_MAX_SLOTS; i++)
    {
        if (s_slots[i].in_use && s_slots[i].running)
        {
            count++;
        }
    }
    xSemaphoreGive(s_mgr_mutex);
    return count;
}

esp_err_t module_manager_get_info_by_index(size_t index, enose_module_info_t *out_info)
{
    if (out_info == NULL || s_mgr_mutex == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }
    xSemaphoreTake(s_mgr_mutex, portMAX_DELAY);
    size_t seen = 0;
    for (size_t i = 0; i < MODULE_MAX_SLOTS; i++)
    {
        if (s_slots[i].in_use && s_slots[i].elf.descriptor != NULL)
        {
            if (seen == index)
            {
                const enose_module_desc_t *d = s_slots[i].elf.descriptor;
                memset(out_info, 0, sizeof(*out_info));
                out_info->loaded = true;
                out_info->running = s_slots[i].running;
                snprintf(out_info->id, sizeof(out_info->id), "%s", d->id);
                snprintf(out_info->name, sizeof(out_info->name), "%s", d->name);
                snprintf(out_info->version, sizeof(out_info->version), "%s", d->version);
                out_info->health_id = d->health_id;
                out_info->bios_gate_id = d->bios_gate_id;
                out_info->state = (d->get_health != NULL) ? d->get_health(s_slots[i].mod_ctx) : MODULE_RUNNING;
                xSemaphoreGive(s_mgr_mutex);
                return ESP_OK;
            }
            seen++;
        }
    }
    xSemaphoreGive(s_mgr_mutex);
    return ESP_ERR_NOT_FOUND;
}


