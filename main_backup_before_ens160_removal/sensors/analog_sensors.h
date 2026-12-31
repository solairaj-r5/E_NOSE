#ifndef ANALOG_SENSORS_H
#define ANALOG_SENSORS_H

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

typedef struct
{
    uint32_t raw_adc;
    uint32_t pin_mv;
    uint32_t sensor_mv;
    float ratio;
} mq_reading_t;

typedef struct
{
    uint32_t raw_adc;
    uint32_t voltage_mv;
    float moisture_pct;
} soil_reading_t;

esp_err_t mq135_init(void);
esp_err_t mq135_read(mq_reading_t *reading);
bool mq135_is_initialized(void);

esp_err_t mq4_init(void);
esp_err_t mq4_read(mq_reading_t *reading);
bool mq4_is_initialized(void);

esp_err_t soil_moisture_init(void);
esp_err_t soil_moisture_read(soil_reading_t *reading);
bool soil_moisture_is_initialized(void);

#endif
