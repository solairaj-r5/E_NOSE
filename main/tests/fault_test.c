#include "fault_test.h"
#include "app_config.h"
#include "system_types.h"
#include "error_manager.h"
#include "health_monitor.h"
#include "system_manager.h"

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static portMUX_TYPE test_lock = portMUX_INITIALIZER_UNLOCKED;

static bool test_running = false;
static fault_test_result_t test_result = {0};

#if ENABLE_FAULT_TEST

static const char *TAG = "FAULT_TEST";

static void test_delay(uint32_t milliseconds)
{
    TickType_t ticks = pdMS_TO_TICKS(milliseconds);

    vTaskDelay(ticks > 0 ? ticks : 1);
}

static void record_result(const char *name, bool passed)
{
    portENTER_CRITICAL(&test_lock);

    test_result.total++;

    if (passed)
    {
        test_result.passed++;
    }
    else
    {
        test_result.failed++;
    }

    portEXIT_CRITICAL(&test_lock);

    if (passed)
    {
        ESP_LOGI(TAG, "[PASS] %s", name);
    }
    else
    {
        ESP_LOGE(TAG, "[FAIL] %s", name);
    }
}

static bool check_module_state(module_state_t expected)
{
    module_health_t health;

    esp_err_t ret = health_monitor_get_health(
        MODULE_BMP280,
        &health
    );

    return ret == ESP_OK && health.state == expected;
}

static void fault_test_task(void *arg)
{
    (void)arg;

    ESP_LOGI(TAG, "====================================");
    ESP_LOGI(TAG, "FAULT ISOLATION TEST STARTED");
    ESP_LOGI(TAG, "Running on Core %d", (int)xPortGetCoreID());
    ESP_LOGI(TAG, "====================================");

    /*
     * T01: Simulate successful BMP280 initialization.
     */

    esp_err_t ret = health_monitor_set_state(
        MODULE_BMP280,
        MODULE_RUNNING
    );

    esp_err_t heartbeat_ret =
        health_monitor_heartbeat(MODULE_BMP280);

    record_result(
        "T01 - BMP280 initialization",
        ret == ESP_OK &&
        heartbeat_ret == ESP_OK &&
        check_module_state(MODULE_RUNNING)
    );

    test_delay(2000);

    /*
     * T02: Simulate a BMP280 communication timeout.
     */

    ESP_LOGW(TAG, "Injecting simulated BMP280 timeout");

    ret = health_monitor_report_error(
        MODULE_BMP280,
        ESP_ERR_TIMEOUT
    );

    system_manager_update_state();

    record_result(
        "T02 - Error detection and degradation",
        ret == ESP_OK &&
        check_module_state(MODULE_DEGRADED) &&
        error_manager_has_error(MODULE_BMP280)
    );

    /*
     * T03: Stop sending heartbeats.
     * Allow the health monitor to detect the timeout.
     */

    ESP_LOGI(TAG, "Waiting for heartbeat timeout");

    test_delay(
        HEARTBEAT_TIMEOUT_MS +
        (2 * HEALTH_CHECK_INTERVAL_MS)
    );

    system_manager_update_state();

    record_result(
        "T03 - Heartbeat timeout detection",
        check_module_state(MODULE_OFFLINE)
    );

    /*
     * T04: Verify that the core system remains operational.
     */

    record_result(
        "T04 - Core system fault isolation",
        system_manager_is_operational() &&
        system_manager_get_state() == SYSTEM_DEGRADED &&
        health_monitor_is_healthy(MODULE_SYSTEM)
    );

    system_manager_print_status();

    test_delay(2000);

    /*
     * T05: Simulate recovery initiation.
     */

    ESP_LOGI(TAG, "Starting simulated module recovery");

    ret = health_monitor_record_recovery(
        MODULE_BMP280
    );

    record_result(
        "T05 - Recovery initiation",
        ret == ESP_OK &&
        check_module_state(MODULE_RECOVERING)
    );

    test_delay(2000);

    /*
     * T06: Simulate successful recovery.
     */

    ret = health_monitor_set_state(
        MODULE_BMP280,
        MODULE_RUNNING
    );

    heartbeat_ret =
        health_monitor_heartbeat(MODULE_BMP280);

    error_manager_clear(MODULE_BMP280);

    system_manager_update_state();

    record_result(
        "T06 - Recovery completion",
        ret == ESP_OK &&
        heartbeat_ret == ESP_OK &&
        check_module_state(MODULE_RUNNING) &&
        !error_manager_has_error(MODULE_BMP280) &&
        system_manager_get_state() == SYSTEM_RUNNING
    );

    system_manager_print_status();

    /*
     * Restore the module to its original state.
     * The physical BMP280 is not integrated yet.
     */

    ret = health_monitor_set_state(
        MODULE_BMP280,
        MODULE_NOT_INITIALIZED
    );

    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to restore BMP280 state");
    }

    system_manager_update_state();

    fault_test_result_t final_result;

    portENTER_CRITICAL(&test_lock);

    test_result.completed = true;
    final_result = test_result;
    test_running = false;

    portEXIT_CRITICAL(&test_lock);

    ESP_LOGI(TAG, "====================================");
    ESP_LOGI(TAG, "FAULT ISOLATION TEST COMPLETED");
    ESP_LOGI(TAG, "Total tests : %lu",
             (unsigned long)final_result.total);
    ESP_LOGI(TAG, "Passed      : %lu",
             (unsigned long)final_result.passed);
    ESP_LOGI(TAG, "Failed      : %lu",
             (unsigned long)final_result.failed);
    ESP_LOGI(TAG, "====================================");

    vTaskDelete(NULL);
}

#endif

esp_err_t fault_test_start(void)
{
#if ENABLE_FAULT_TEST

    if (!system_manager_is_operational())
    {
        return ESP_ERR_INVALID_STATE;
    }

    portENTER_CRITICAL(&test_lock);

    if (test_running)
    {
        portEXIT_CRITICAL(&test_lock);
        return ESP_ERR_INVALID_STATE;
    }

    test_result = (fault_test_result_t){0};
    test_running = true;

    portEXIT_CRITICAL(&test_lock);

    BaseType_t result = xTaskCreatePinnedToCore(
        fault_test_task,
        "fault_test",
        FAULT_TEST_TASK_STACK_SIZE,
        NULL,
        FAULT_TEST_TASK_PRIORITY,
        NULL,
        FAULT_TEST_TASK_CORE
    );

    if (result != pdPASS)
    {
        portENTER_CRITICAL(&test_lock);
        test_running = false;
        portEXIT_CRITICAL(&test_lock);

        ESP_LOGE(TAG, "Failed to create fault test task");

        return ESP_ERR_NO_MEM;
    }

    ESP_LOGI(TAG, "Fault test task created");

    return ESP_OK;

#else

    return ESP_ERR_NOT_SUPPORTED;

#endif
}

bool fault_test_is_running(void)
{
    bool running;

    portENTER_CRITICAL(&test_lock);

    running = test_running;

    portEXIT_CRITICAL(&test_lock);

    return running;
}

esp_err_t fault_test_get_result(
    fault_test_result_t *result
)
{
    if (result == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    portENTER_CRITICAL(&test_lock);

    *result = test_result;

    portEXIT_CRITICAL(&test_lock);

    return ESP_OK;
}
