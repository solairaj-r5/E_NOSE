#ifndef HAL_ADC_H
#define HAL_ADC_H

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "esp_adc/adc_oneshot.h"

esp_err_t hal_adc_init(void);
bool hal_adc_is_initialized(void);
bool hal_adc_is_unit1_initialized(void);
bool hal_adc_is_unit2_initialized(void);

esp_err_t hal_adc_configure_channel(
    adc_unit_t unit,
    adc_channel_t channel
);

esp_err_t hal_adc_read_averaged(
    adc_unit_t unit,
    adc_channel_t channel,
    uint8_t sample_count,
    uint32_t *out_raw,
    uint32_t *out_mv
);

#endif

