#include "data_manager.h"
#include "app_config.h"

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static SemaphoreHandle_t data_mutex = NULL;

static bmp280_data_t bmp280_data = {0};
static dht11_data_t dht11_data = {0};
static mq_sensor_data_t mq135_data = {0};
static mq_sensor_data_t mq4_data = {0};
static soil_data_t soil_data = {0};
static ens160_data_t ens160_data = {0};

esp_err_t data_manager_init(void)
{
    if (data_mutex != NULL)
    {
        return ESP_OK;
    }

    data_mutex = xSemaphoreCreateMutex();

    if (data_mutex == NULL)
    {
        return ESP_ERR_NO_MEM;
    }

    return ESP_OK;
}

#define DEFINE_DATA_ACCESSORS(name, type, storage)                          \
    esp_err_t data_manager_set_##name(const type *data)                     \
    {                                                                       \
        if (data == NULL) return ESP_ERR_INVALID_ARG;                       \
        if (data_mutex == NULL) return ESP_ERR_INVALID_STATE;               \
        if (xSemaphoreTake(data_mutex,                                      \
            pdMS_TO_TICKS(DATA_LOCK_TIMEOUT_MS)) != pdTRUE)                 \
        {                                                                   \
            return ESP_ERR_TIMEOUT;                                         \
        }                                                                   \
        storage = *data;                                                    \
        xSemaphoreGive(data_mutex);                                         \
        return ESP_OK;                                                      \
    }                                                                       \
    esp_err_t data_manager_get_##name(type *data)                           \
    {                                                                       \
        if (data == NULL) return ESP_ERR_INVALID_ARG;                       \
        if (data_mutex == NULL) return ESP_ERR_INVALID_STATE;               \
        if (xSemaphoreTake(data_mutex,                                      \
            pdMS_TO_TICKS(DATA_LOCK_TIMEOUT_MS)) != pdTRUE)                 \
        {                                                                   \
            return ESP_ERR_TIMEOUT;                                         \
        }                                                                   \
        *data = storage;                                                    \
        xSemaphoreGive(data_mutex);                                         \
        return ESP_OK;                                                      \
    }

DEFINE_DATA_ACCESSORS(bmp280, bmp280_data_t, bmp280_data)
DEFINE_DATA_ACCESSORS(dht11, dht11_data_t, dht11_data)
DEFINE_DATA_ACCESSORS(mq135, mq_sensor_data_t, mq135_data)
DEFINE_DATA_ACCESSORS(mq4, mq_sensor_data_t, mq4_data)
DEFINE_DATA_ACCESSORS(soil, soil_data_t, soil_data)
DEFINE_DATA_ACCESSORS(ens160, ens160_data_t, ens160_data)
