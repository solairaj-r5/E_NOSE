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

    uint8_t opmode;
    uint8_t validity;

    bool raw_rs_available;
    uint16_t rs1_raw;
    float rs4_ohms;

} ens160_reading_t;

esp_err_t ens160_init(void);
void ens160_deinit(void);
esp_err_t ens160_read(ens160_reading_t *reading);
bool ens160_is_initialized(void);
uint8_t ens160_get_address(void);

#endif