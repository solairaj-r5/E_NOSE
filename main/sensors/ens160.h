#ifndef ENS160_H
#define ENS160_H

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

typedef struct
{
    uint8_t aqi;
    uint16_t tvoc_ppb;
    uint16_t eco2_ppm;
    uint8_t validity;
} ens160_reading_t;

esp_err_t ens160_init(void);
esp_err_t ens160_set_env_compensation(float temperature_c, float humidity_pct);
esp_err_t ens160_read(ens160_reading_t *reading);
bool ens160_is_initialized(void);

#endif
