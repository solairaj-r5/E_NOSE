#ifndef BMP280_H
#define BMP280_H

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

typedef struct
{
    float temperature_c;
    float pressure_pa;
    float pressure_hpa;
} bmp280_reading_t;

esp_err_t bmp280_init(void);
void bmp280_deinit(void);
esp_err_t bmp280_read(bmp280_reading_t *reading);
bool bmp280_is_initialized(void);
uint8_t bmp280_get_address(void);

#endif
