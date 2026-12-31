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
    uint8_t opmode;
    bool data_ready;
    bool gpr_ready;
    bool raw_rs_available;
    uint16_t rs1_raw;          /* GPR_READ[0:1] (0x48-0x49) arbitrary log units */
    uint16_t rs4_raw;          /* GPR_READ[6:7] (0x4E-0x4F) raw value */
    float rs4_ohms;            /* 2^(rs4_raw / 2048) when gpr_ready */
} ens160_reading_t;

esp_err_t ens160_init(void);
void ens160_deinit(void);
esp_err_t ens160_set_env_compensation(float temperature_c, float humidity_pct);
esp_err_t ens160_read(ens160_reading_t *reading);
esp_err_t ens160_get_opmode(uint8_t *opmode);
bool ens160_is_initialized(void);

#endif
