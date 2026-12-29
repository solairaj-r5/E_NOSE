#include "error_manager.h"
#include "app_config.h"

#include "esp_log.h"

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

/* ================= INTERNAL CONFIGURATION ================= */

static const char *TAG = "ERROR_MANAGER";

/* ================= ERROR RECORD ================= */

typedef struct
{
    esp_err_t last_error;
    uint32_t error_count;
    bool active_error;

} error_record_t;

/* ================= INTERNAL VARIABLES ================= */

static error_record_t error_records[MODULE_COUNT];

static SemaphoreHandle_t error_mutex = NULL;

/* ================= INTERNAL FUNCTIONS ================= */

static bool is_valid_module(module_id_t module)
{
    return (module >= MODULE_SYSTEM &&
            module < MODULE_COUNT);
}

static bool lock_error_manager(void)
{
    if (error_mutex == NULL)
    {
        return false;
    }

    return xSemaphoreTake(
        error_mutex,
        pdMS_TO_TICKS(DATA_LOCK_TIMEOUT_MS)
    ) == pdTRUE;
}

static void unlock_error_manager(void)
{
    xSemaphoreGive(error_mutex);
}

/* ================= INITIALIZATION ================= */

esp_err_t error_manager_init(void)
{
    if (error_mutex != NULL)
    {
        return ESP_OK;
    }

    error_mutex = xSemaphoreCreateMutex();

    if (error_mutex == NULL)
    {
        ESP_LOGE(TAG, "Failed to create error mutex");
        return ESP_ERR_NO_MEM;
    }

    for (int i = 0; i < MODULE_COUNT; i++)
    {
        error_records[i].last_error = ESP_OK;
        error_records[i].error_count = 0;
        error_records[i].active_error = false;
    }

    ESP_LOGI(TAG, "Error Manager initialized");

    return ESP_OK;
}

/* ================= REPORT ERROR ================= */

void error_manager_report(
    module_id_t module,
    esp_err_t error,
    const char *message
)
{
    if (!is_valid_module(module))
    {
        ESP_LOGW(TAG, "Invalid module identifier");
        return;
    }

    if (error == ESP_OK)
    {
        return;
    }

    if (!lock_error_manager())
    {
        ESP_LOGW(TAG, "Unable to lock error manager");
        return;
    }

    error_records[module].last_error = error;

    if (error_records[module].error_count < UINT32_MAX)
    {
        error_records[module].error_count++;
    }

    error_records[module].active_error = true;

    uint32_t count = error_records[module].error_count;

    unlock_error_manager();

    ESP_LOGE(
        TAG,
        "[%s] %s | Error: %s | Count: %lu",
        error_manager_get_module_name(module),
        message != NULL ? message : "Module error",
        esp_err_to_name(error),
        (unsigned long)count
    );
}

/* ================= CLEAR ACTIVE ERROR ================= */

void error_manager_clear(module_id_t module)
{
    if (!is_valid_module(module))
    {
        return;
    }

    if (!lock_error_manager())
    {
        ESP_LOGW(TAG, "Unable to clear module error");
        return;
    }

    bool was_active = error_records[module].active_error;

    error_records[module].active_error = false;

    unlock_error_manager();

    if (was_active)
    {
        ESP_LOGI(
            TAG,
            "[%s] Active error cleared",
            error_manager_get_module_name(module)
        );
    }
}

/* ================= GET LAST ERROR ================= */

esp_err_t error_manager_get_last_error(
    module_id_t module
)
{
    if (!is_valid_module(module))
    {
        return ESP_ERR_INVALID_ARG;
    }

    if (error_mutex == NULL)
    {
        return ESP_ERR_INVALID_STATE;
    }

    if (!lock_error_manager())
    {
        return ESP_ERR_TIMEOUT;
    }

    esp_err_t error = error_records[module].last_error;

    unlock_error_manager();

    return error;
}

/* ================= GET ERROR COUNT ================= */

uint32_t error_manager_get_count(
    module_id_t module
)
{
    if (!is_valid_module(module))
    {
        return 0;
    }

    if (!lock_error_manager())
    {
        return 0;
    }

    uint32_t count = error_records[module].error_count;

    unlock_error_manager();

    return count;
}

/* ================= CHECK ACTIVE ERROR ================= */

bool error_manager_has_error(
    module_id_t module
)
{
    if (!is_valid_module(module))
    {
        return true;
    }

    if (!lock_error_manager())
    {
        return true;
    }

    bool active = error_records[module].active_error;

    unlock_error_manager();

    return active;
}

/* ================= MODULE NAME ================= */

const char *error_manager_get_module_name(
    module_id_t module
)
{
    switch (module)
    {
        case MODULE_SYSTEM:
            return "SYSTEM";

        case MODULE_DISPLAY:
            return "DISPLAY";

        case MODULE_TOUCH:
            return "TOUCH";

        case MODULE_UI:
            return "UI";

        case MODULE_I2C:
            return "I2C";

        case MODULE_BMP280:
            return "BMP280";

        case MODULE_SPI:
            return "SPI";

        case MODULE_ADC:
            return "ADC";

        case MODULE_DHT11:
            return "DHT11";

        case MODULE_ENS160:
            return "ENS160";

        case MODULE_MQ135:
            return "MQ135";

        case MODULE_MQ4:
            return "MQ4";

        case MODULE_SOIL:
            return "SOIL";

        case MODULE_OTA:
            return "OTA";

        default:
            return "UNKNOWN";
    }
}


