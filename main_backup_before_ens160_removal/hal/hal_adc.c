#include "hal_adc.h"
#include "app_config.h"

#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_log.h"

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static const char *TAG = "HAL_ADC";

static bool adc_initialized = false;
static SemaphoreHandle_t adc_mutex = NULL;

static adc_oneshot_unit_handle_t adc1_handle = NULL;
static adc_oneshot_unit_handle_t adc2_handle = NULL;

static adc_cali_handle_t adc1_cali = NULL;
static adc_cali_handle_t adc2_cali = NULL;

static bool init_calibration(
    adc_unit_t unit,
    adc_cali_handle_t *out_handle)
{
#if ADC_CALI_SCHEME_CURVE_FITTING_SUPPORTED
    adc_cali_curve_fitting_config_t cali_config = {
        .unit_id = unit,
        .atten = ADC_ATTEN_DB_12,
        .bitwidth = ADC_BITWIDTH_DEFAULT,
    };

    if (adc_cali_create_scheme_curve_fitting(
            &cali_config,
            out_handle) == ESP_OK)
    {
        ESP_LOGI(TAG, "Curve-fitting calibration enabled for ADC%d",
                 (int)unit + 1);
        return true;
    }
#endif
    ESP_LOGW(TAG, "Calibration unavailable for ADC%d; using linear fallback",
             (int)unit + 1);
    *out_handle = NULL;
    return false;
}

esp_err_t hal_adc_init(void)
{
    if (adc_initialized)
    {
        return ESP_OK;
    }

    adc_mutex = xSemaphoreCreateMutex();
    if (adc_mutex == NULL)
    {
        return ESP_ERR_NO_MEM;
    }

    adc_oneshot_unit_init_cfg_t unit1_cfg = {
        .unit_id = ADC_UNIT_1,
        .ulp_mode = ADC_ULP_MODE_DISABLE,
    };

    esp_err_t ret = adc_oneshot_new_unit(&unit1_cfg, &adc1_handle);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "ADC1 init failed: %s", esp_err_to_name(ret));
        return ret;
    }

    adc_oneshot_unit_init_cfg_t unit2_cfg = {
        .unit_id = ADC_UNIT_2,
        .ulp_mode = ADC_ULP_MODE_DISABLE,
    };

    ret = adc_oneshot_new_unit(&unit2_cfg, &adc2_handle);
    if (ret != ESP_OK)
    {
        ESP_LOGW(TAG, "ADC2 init failed (%s); ADC2 channels unavailable",
                 esp_err_to_name(ret));
        adc2_handle = NULL;
    }

    init_calibration(ADC_UNIT_1, &adc1_cali);
    if (adc2_handle != NULL)
    {
        init_calibration(ADC_UNIT_2, &adc2_cali);
    }

    adc_initialized = true;
    ESP_LOGI(TAG, "ADC HAL initialized");
    return ESP_OK;
}

bool hal_adc_is_initialized(void)
{
    return adc_initialized;
}

bool hal_adc_is_unit1_initialized(void)
{
    return adc_initialized && (adc1_handle != NULL);
}

bool hal_adc_is_unit2_initialized(void)
{
    return adc_initialized && (adc2_handle != NULL);
}

esp_err_t hal_adc_configure_channel(
    adc_unit_t unit,
    adc_channel_t channel)
{
    if (!adc_initialized)
    {
        return ESP_ERR_INVALID_STATE;
    }

    adc_oneshot_unit_handle_t handle =
        (unit == ADC_UNIT_1) ? adc1_handle : adc2_handle;

    if (handle == NULL)
    {
        return ESP_ERR_NOT_SUPPORTED;
    }

    adc_oneshot_chan_cfg_t chan_cfg = {
        .atten = ADC_ATTEN_DB_12,
        .bitwidth = ADC_BITWIDTH_DEFAULT,
    };

    if (xSemaphoreTake(adc_mutex,
        pdMS_TO_TICKS(DATA_LOCK_TIMEOUT_MS)) != pdTRUE)
    {
        return ESP_ERR_TIMEOUT;
    }

    esp_err_t ret = adc_oneshot_config_channel(handle, channel, &chan_cfg);

    xSemaphoreGive(adc_mutex);
    return ret;
}

esp_err_t hal_adc_read_averaged(
    adc_unit_t unit,
    adc_channel_t channel,
    uint8_t sample_count,
    uint32_t *out_raw,
    uint32_t *out_mv)
{
    if (!adc_initialized || out_raw == NULL || out_mv == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    if (sample_count == 0)
    {
        sample_count = 1;
    }

    adc_oneshot_unit_handle_t handle =
        (unit == ADC_UNIT_1) ? adc1_handle : adc2_handle;
    adc_cali_handle_t cali =
        (unit == ADC_UNIT_1) ? adc1_cali : adc2_cali;

    if (handle == NULL)
    {
        return ESP_ERR_NOT_SUPPORTED;
    }

    if (xSemaphoreTake(adc_mutex,
        pdMS_TO_TICKS(DATA_LOCK_TIMEOUT_MS)) != pdTRUE)
    {
        return ESP_ERR_TIMEOUT;
    }

    uint64_t sum_raw = 0;
    uint8_t valid_samples = 0;
    esp_err_t last_err = ESP_OK;

    for (uint8_t i = 0; i < sample_count; i++)
    {
        int raw = 0;
        esp_err_t ret = adc_oneshot_read(handle, channel, &raw);
        if (ret == ESP_OK)
        {
            sum_raw += (uint32_t)raw;
            valid_samples++;
        }
        else
        {
            last_err = ret;
        }
    }

    if (valid_samples == 0)
    {
        xSemaphoreGive(adc_mutex);
        return last_err;
    }

    uint32_t avg_raw = (uint32_t)(sum_raw / valid_samples);
    int mv = 0;

    if (cali != NULL &&
        adc_cali_raw_to_voltage(cali, (int)avg_raw, &mv) == ESP_OK)
    {
        *out_mv = (uint32_t)mv;
    }
    else
    {
        /* 12-bit ADC (0-4095) at 12 dB attenuation (~3300 mV full scale) */
        *out_mv = (avg_raw * 3300U) / 4095U;
    }

    *out_raw = avg_raw;

    xSemaphoreGive(adc_mutex);
    return ESP_OK;
}

