#ifndef SYSTEM_TYPES_H
#define SYSTEM_TYPES_H

#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"

/* ================= MODULE IDENTIFIERS ================= */

typedef enum
{
    MODULE_SYSTEM = 0,
    MODULE_DISPLAY,
    MODULE_TOUCH,
    MODULE_UI,
    MODULE_I2C,
    MODULE_SPI,
    MODULE_ADC,
    MODULE_BMP280,
    MODULE_DHT11,
    MODULE_ENS160,
    MODULE_MQ135,
    MODULE_MQ4,
    MODULE_SOIL,
    MODULE_OTA,

    MODULE_COUNT

} module_id_t;

/* ================= MODULE STATES ================= */

typedef enum
{
    MODULE_NOT_INITIALIZED = 0,
    MODULE_INITIALIZING,
    MODULE_RUNNING,
    MODULE_DEGRADED,
    MODULE_OFFLINE,
    MODULE_RECOVERING,
    MODULE_FAILED

} module_state_t;

/* ================= MODULE HEALTH INFORMATION ================= */

typedef struct
{
    module_id_t id;
    module_state_t state;

    esp_err_t last_error;

    uint32_t error_count;
    uint32_t recovery_count;

    uint64_t last_heartbeat_ms;

} module_health_t;

#endif
