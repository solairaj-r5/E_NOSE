#ifndef SENSOR_DATA_H
#define SENSOR_DATA_H

#include <stdbool.h>
#include <stdint.h>

typedef struct
{
    float temperature_c;
    float pressure_hpa;
    int64_t timestamp_ms;
    bool valid;
} bmp280_data_t;

typedef struct
{
    float temperature_c;
    float humidity_pct;
    int64_t timestamp_ms;
    bool valid;
} dht11_data_t;

typedef struct
{
    uint8_t aqi;          /* 1 = Excellent, 2 = Good, 3 = Moderate, 4 = Poor, 5 = Unhealthy */
    uint16_t tvoc_ppb;    /* Total Volatile Organic Compounds (ppb) */
    uint16_t eco2_ppm;    /* Equivalent CO2 (ppm) */
    uint8_t validity;     /* ENS160 device status validity flag */
    int64_t timestamp_ms;
    bool valid;
} ens160_data_t;

typedef struct
{
    uint32_t raw_adc;
    uint32_t pin_mv;
    uint32_t sensor_mv;
    float ratio;          /* Relative voltage ratio (0.0 - 1.0 of 5V rail) */
    bool warmed_up;
    int64_t timestamp_ms;
    bool valid;
} mq_sensor_data_t;

typedef struct
{
    uint32_t raw_adc;
    uint32_t voltage_mv;
    float moisture_pct;
    int64_t timestamp_ms;
    bool valid;
} soil_data_t;

#endif
