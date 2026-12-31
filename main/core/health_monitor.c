#include "health_monitor.h"
#include "error_manager.h"
#include "app_config.h"

#include "esp_log.h"
#include "esp_timer.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

/* ================= INTERNAL VARIABLES ================= */

static const char *TAG = "HEALTH_MONITOR";

static module_health_t module_health[MODULE_COUNT];

static SemaphoreHandle_t health_mutex = NULL;
static TaskHandle_t health_task_handle = NULL;

/* ================= INTERNAL FUNCTIONS ================= */

static bool is_valid_module(module_id_t module)
{
    return module >= MODULE_SYSTEM &&
           module < MODULE_COUNT;
}

static uint64_t get_time_ms(void)
{
    return (uint64_t)(esp_timer_get_time() / 1000);
}

static bool lock_health(void)
{
    if (health_mutex == NULL)
    {
        return false;
    }

    return xSemaphoreTake(
        health_mutex,
        pdMS_TO_TICKS(DATA_LOCK_TIMEOUT_MS)
    ) == pdTRUE;
}

static void unlock_health(void)
{
    xSemaphoreGive(health_mutex);
}

/* ================= INITIALIZATION ================= */

esp_err_t health_monitor_init(void)
{
    if (health_mutex != NULL)
    {
        return ESP_OK;
    }

    health_mutex = xSemaphoreCreateMutex();

    if (health_mutex == NULL)
    {
        ESP_LOGE(TAG, "Failed to create health mutex");
        return ESP_ERR_NO_MEM;
    }

    for (int i = 0; i < MODULE_COUNT; i++)
    {
        module_health[i].id = (module_id_t)i;
        module_health[i].state = MODULE_NOT_INITIALIZED;
        module_health[i].last_error = ESP_OK;
        module_health[i].error_count = 0;
        module_health[i].recovery_count = 0;
        module_health[i].last_heartbeat_ms = 0;
    }

    ESP_LOGI(TAG, "Health Monitor initialized");

    return ESP_OK;
}

/* ================= MODULE STATE MANAGEMENT ================= */

esp_err_t health_monitor_set_state(
    module_id_t module,
    module_state_t state
)
{
    if (!is_valid_module(module))
    {
        return ESP_ERR_INVALID_ARG;
    }

    if (state < MODULE_NOT_INITIALIZED ||
        state > MODULE_FAILED)
    {
        return ESP_ERR_INVALID_ARG;
    }

    if (!lock_health())
    {
        return ESP_ERR_TIMEOUT;
    }

    module_state_t previous_state =
        module_health[module].state;

    module_health[module].state = state;

    if (state == MODULE_RUNNING)
    {
        module_health[module].last_heartbeat_ms =
            get_time_ms();

        module_health[module].last_error = ESP_OK;
    }

    unlock_health();

    if (previous_state != state)
    {
        ESP_LOGI(
            TAG,
            "[%s] %s -> %s",
            error_manager_get_module_name(module),
            health_monitor_get_state_name(previous_state),
            health_monitor_get_state_name(state)
        );
    }

    return ESP_OK;
}

/* ================= HEARTBEAT MANAGEMENT ================= */

esp_err_t health_monitor_heartbeat(module_id_t module)
{
    if (!is_valid_module(module))
    {
        return ESP_ERR_INVALID_ARG;
    }

    if (!lock_health())
    {
        return ESP_ERR_TIMEOUT;
    }

    module_health[module].last_heartbeat_ms =
        get_time_ms();

    unlock_health();

    return ESP_OK;
}

/* ================= ERROR MANAGEMENT ================= */

esp_err_t health_monitor_report_error(
    module_id_t module,
    esp_err_t error
)
{
    if (!is_valid_module(module) || error == ESP_OK)
    {
        return ESP_ERR_INVALID_ARG;
    }

    if (!lock_health())
    {
        return ESP_ERR_TIMEOUT;
    }

    module_health[module].last_error = error;

    if (module_health[module].error_count < UINT32_MAX)
    {
        module_health[module].error_count++;
    }

    if (module_health[module].state == MODULE_RUNNING)
    {
        module_health[module].state = MODULE_DEGRADED;
    }

    unlock_health();

    error_manager_report(
        module,
        error,
        "Health Monitor detected module error"
    );

    return ESP_OK;
}

/* ================= RECOVERY MANAGEMENT ================= */

esp_err_t health_monitor_record_recovery(
    module_id_t module
)
{
    if (!is_valid_module(module))
    {
        return ESP_ERR_INVALID_ARG;
    }

    if (!lock_health())
    {
        return ESP_ERR_TIMEOUT;
    }

    if (module_health[module].recovery_count < UINT32_MAX)
    {
        module_health[module].recovery_count++;
    }

    module_health[module].state = MODULE_RECOVERING;

    uint32_t count =
        module_health[module].recovery_count;

    unlock_health();

    ESP_LOGI(
        TAG,
        "[%s] Recovery attempt: %lu",
        error_manager_get_module_name(module),
        (unsigned long)count
    );

    return ESP_OK;
}

/* ================= GET MODULE HEALTH ================= */

esp_err_t health_monitor_get_health(
    module_id_t module,
    module_health_t *health
)
{
    if (!is_valid_module(module) || health == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    if (!lock_health())
    {
        return ESP_ERR_TIMEOUT;
    }

    *health = module_health[module];

    unlock_health();

    return ESP_OK;
}

/* ================= CHECK MODULE HEALTH ================= */

bool health_monitor_is_healthy(module_id_t module)
{
    module_health_t health;

    if (health_monitor_get_health(
            module,
            &health
        ) != ESP_OK)
    {
        return false;
    }

    return health.state == MODULE_RUNNING;
}

/* ================= STATE NAME ================= */

const char *health_monitor_get_state_name(
    module_state_t state
)
{
    switch (state)
    {
        case MODULE_NOT_INITIALIZED:
            return "NOT_INITIALIZED";

        case MODULE_INITIALIZING:
            return "INITIALIZING";

        case MODULE_RUNNING:
            return "RUNNING";

        case MODULE_DEGRADED:
            return "DEGRADED";

        case MODULE_OFFLINE:
            return "OFFLINE";

        case MODULE_RECOVERING:
            return "RECOVERING";

        case MODULE_FAILED:
            return "FAILED";

        default:
            return "UNKNOWN";
    }
}

/* ================= HEARTBEAT TIMEOUT CHECK ================= */

static void check_heartbeat_timeout(void)
{
    for (int i = 0; i < MODULE_COUNT; i++)
    {
        module_id_t module = (module_id_t)i;

        /* Only independent heartbeat-producing tasks */

        if (module != MODULE_UI &&
            module != MODULE_BMP280 &&
            module != MODULE_DHT11 &&
            module != MODULE_MQ135 &&
            module != MODULE_MQ4 &&
            module != MODULE_SOIL &&
            module != MODULE_ENS160)
        {
            continue;
        }

        if (!lock_health())
        {
            continue;
        }

        bool timed_out = false;

        uint64_t current_time = get_time_ms();

        if (module_health[i].state == MODULE_RUNNING ||
            module_health[i].state == MODULE_DEGRADED)
        {
            uint64_t elapsed =
                current_time -
                module_health[i].last_heartbeat_ms;

            if (elapsed >= HEARTBEAT_TIMEOUT_MS)
            {
                module_health[i].state = MODULE_OFFLINE;

                module_health[i].last_error =
                    ESP_ERR_TIMEOUT;

                if (module_health[i].error_count <
                    UINT32_MAX)
                {
                    module_health[i].error_count++;
                }

                timed_out = true;
            }
        }

        unlock_health();

        if (timed_out)
        {
            error_manager_report(
                module,
                ESP_ERR_TIMEOUT,
                "Heartbeat timeout"
            );

            ESP_LOGW(
                TAG,
                "[%s] Heartbeat timeout - OFFLINE",
                error_manager_get_module_name(module)
            );
        }
    }
}

/* ================= HEALTH STATUS PRINT ================= */

void health_monitor_print_status(void)
{
    ESP_LOGI(
        TAG,
        "========== MODULE HEALTH STATUS =========="
    );

    for (int i = 0; i < MODULE_COUNT; i++)
    {
        module_health_t health;

        if (health_monitor_get_health(
                (module_id_t)i,
                &health
            ) != ESP_OK)
        {
            continue;
        }

        ESP_LOGI(
            TAG,
            "%-8s | %-16s | Errors: %lu | Recovery: %lu",
            error_manager_get_module_name(health.id),
            health_monitor_get_state_name(health.state),
            (unsigned long)health.error_count,
            (unsigned long)health.recovery_count
        );
    }

    ESP_LOGI(
        TAG,
        "=========================================="
    );
}

/* ================= HEALTH MONITOR TASK ================= */

static void health_monitor_task(void *parameter)
{
    (void)parameter;

    ESP_LOGI(
        TAG,
        "Health Monitor task running on Core %d",
        xPortGetCoreID()
    );

    while (1)
    {
        check_heartbeat_timeout();

        vTaskDelay(
            pdMS_TO_TICKS(HEALTH_CHECK_INTERVAL_MS)
        );
    }
}

/* ================= START HEALTH MONITOR ================= */

esp_err_t health_monitor_start(void)
{
    if (health_mutex == NULL)
    {
        return ESP_ERR_INVALID_STATE;
    }

    if (health_task_handle != NULL)
    {
        return ESP_OK;
    }

    BaseType_t result = xTaskCreatePinnedToCore(
        health_monitor_task,
        "health_monitor",
        HEALTH_TASK_STACK_SIZE,
        NULL,
        HEALTH_TASK_PRIORITY,
        &health_task_handle,
        HEALTH_TASK_CORE
    );

    if (result != pdPASS)
    {
        health_task_handle = NULL;

        ESP_LOGE(
            TAG,
            "Failed to create Health Monitor task"
        );

        return ESP_ERR_NO_MEM;
    }

    ESP_LOGI(TAG, "Health Monitor task created");

    return ESP_OK;
}


