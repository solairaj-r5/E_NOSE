#include "system_manager.h"
#include "error_manager.h"
#include "health_monitor.h"

#include "esp_log.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

/* ================= INTERNAL VARIABLES ================= */

static const char *TAG = "SYSTEM_MANAGER";

static system_state_t current_state =
    SYSTEM_NOT_INITIALIZED;

static portMUX_TYPE system_lock =
    portMUX_INITIALIZER_UNLOCKED;

/* ================= INTERNAL STATE MANAGEMENT ================= */

static void system_manager_set_state(
    system_state_t state
)
{
    portENTER_CRITICAL(&system_lock);

    system_state_t previous_state = current_state;

    current_state = state;

    portEXIT_CRITICAL(&system_lock);

    if (previous_state != state)
    {
        ESP_LOGI(
            TAG,
            "System state: %s -> %s",
            system_manager_get_state_name(previous_state),
            system_manager_get_state_name(state)
        );
    }
}

/* ================= SYSTEM INITIALIZATION ================= */

esp_err_t system_manager_init(void)
{
    if (system_manager_get_state() == SYSTEM_READY ||
        system_manager_is_operational())
    {
        return ESP_OK;
    }

    system_manager_set_state(SYSTEM_INITIALIZING);

    ESP_LOGI(TAG, "Initializing core system");

    /* Initialize Error Manager */

    esp_err_t ret = error_manager_init();

    if (ret != ESP_OK)
    {
        ESP_LOGE(
            TAG,
            "Error Manager initialization failed: %s",
            esp_err_to_name(ret)
        );

        system_manager_set_state(SYSTEM_FAILED);

        return ret;
    }

    /* Initialize Health Monitor */

    ret = health_monitor_init();

    if (ret != ESP_OK)
    {
        error_manager_report(
            MODULE_SYSTEM,
            ret,
            "Health Monitor initialization failed"
        );

        system_manager_set_state(SYSTEM_FAILED);

        return ret;
    }

    ret = health_monitor_set_state(
        MODULE_SYSTEM,
        MODULE_INITIALIZING
    );

    if (ret != ESP_OK)
    {
        system_manager_set_state(SYSTEM_FAILED);

        return ret;
    }

    system_manager_set_state(SYSTEM_READY);

    ESP_LOGI(TAG, "Core system initialized successfully");

    return ESP_OK;
}

/* ================= START SYSTEM ================= */

esp_err_t system_manager_start(void)
{
    if (system_manager_is_operational())
    {
        return ESP_OK;
    }

    if (system_manager_get_state() != SYSTEM_READY)
    {
        return ESP_ERR_INVALID_STATE;
    }

    ESP_LOGI(TAG, "Starting core system services");

    esp_err_t ret = health_monitor_start();

    if (ret != ESP_OK)
    {
        health_monitor_report_error(
            MODULE_SYSTEM,
            ret
        );

        health_monitor_set_state(
            MODULE_SYSTEM,
            MODULE_FAILED
        );

        system_manager_set_state(SYSTEM_FAILED);

        return ret;
    }

    ret = health_monitor_set_state(
        MODULE_SYSTEM,
        MODULE_RUNNING
    );

    if (ret != ESP_OK)
    {
        system_manager_set_state(SYSTEM_FAILED);

        return ret;
    }

    error_manager_clear(MODULE_SYSTEM);

    system_manager_set_state(SYSTEM_RUNNING);

    ESP_LOGI(TAG, "Core system services started");

    return ESP_OK;
}

/* ================= GET SYSTEM STATE ================= */

system_state_t system_manager_get_state(void)
{
    portENTER_CRITICAL(&system_lock);

    system_state_t state = current_state;

    portEXIT_CRITICAL(&system_lock);

    return state;
}

/* ================= CHECK SYSTEM OPERATION ================= */

bool system_manager_is_operational(void)
{
    system_state_t state =
        system_manager_get_state();

    return state == SYSTEM_RUNNING ||
           state == SYSTEM_DEGRADED;
}

/* ================= UPDATE SYSTEM STATE ================= */

void system_manager_update_state(void)
{
    if (!system_manager_is_operational())
    {
        return;
    }

    bool degraded = false;

    for (int i = 0; i < MODULE_COUNT; i++)
    {
        module_health_t health;

        esp_err_t ret = health_monitor_get_health(
            (module_id_t)i,
            &health
        );

        if (ret != ESP_OK)
        {
            degraded = true;
            continue;
        }

        /* Critical core system failure */

        if (health.id == MODULE_SYSTEM &&
            health.state == MODULE_FAILED)
        {
            system_manager_set_state(SYSTEM_FAILED);

            return;
        }

        /* Recoverable or independent module failures */

        if (health.state == MODULE_DEGRADED ||
            health.state == MODULE_OFFLINE ||
            health.state == MODULE_RECOVERING ||
            health.state == MODULE_FAILED)
        {
            degraded = true;
        }
    }

    if (degraded)
    {
        system_manager_set_state(SYSTEM_DEGRADED);
    }
    else
    {
        system_manager_set_state(SYSTEM_RUNNING);
    }
}

/* ================= SYSTEM STATE NAME ================= */

const char *system_manager_get_state_name(
    system_state_t state
)
{
    switch (state)
    {
        case SYSTEM_NOT_INITIALIZED:
            return "NOT_INITIALIZED";

        case SYSTEM_INITIALIZING:
            return "INITIALIZING";

        case SYSTEM_READY:
            return "READY";

        case SYSTEM_RUNNING:
            return "RUNNING";

        case SYSTEM_DEGRADED:
            return "DEGRADED";

        case SYSTEM_FAILED:
            return "FAILED";

        default:
            return "UNKNOWN";
    }
}

/* ================= SYSTEM DIAGNOSTICS ================= */

void system_manager_print_status(void)
{
    ESP_LOGI(
        TAG,
        "========== SYSTEM STATUS =========="
    );

    ESP_LOGI(
        TAG,
        "System State: %s",
        system_manager_get_state_name(
            system_manager_get_state()
        )
    );

    ESP_LOGI(
        TAG,
        "System Operational: %s",
        system_manager_is_operational() ?
        "YES" : "NO"
    );

    health_monitor_print_status();

    ESP_LOGI(
        TAG,
        "==================================="
    );
}
