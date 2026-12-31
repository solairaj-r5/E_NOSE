
#ifndef SENSOR_DATA_H
#define SENSOR_DATA_H

#include <stdbool.h>
#include <stdint.h>

typedef struct
{
    float temperature_c;
    float pressure_pa;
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
    uint32_t raw_adc;
    uint32_t pin_mv;
    uint32_t sensor_mv;
    float ratio;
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

typedef struct
{
    uint8_t aqi;
    uint16_t tvoc_ppb;
    uint16_t eco2_ppm;

    /* Diagnostic information */
    uint8_t opmode;
    uint8_t validity;

    /* Raw resistance diagnostics */
    bool raw_rs_available;
    uint16_t rs1_raw;
    float rs4_ohms;

    int64_t timestamp_ms;
    bool valid;
} ens160_data_t;

#endif
