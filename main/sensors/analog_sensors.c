#include "analog_sensors.h"
#include "hal_adc.h"
#include "board_config.h"
#include "app_config.h"
#include "driver/gpio.h"

#define ADC_SAMPLE_COUNT 16
#define ADC_MIN_VALID_MV 120
#define ADC_MAX_VALID_MV 3280

static bool mq135_ready = false;
static bool mq4_ready = false;
static bool soil_ready = false;

static esp_err_t read_mq_channel(
    adc_unit_t unit,
    adc_channel_t channel,
    mq_reading_t *reading)
{
    if (reading == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    uint32_t raw = 0;
    uint32_t pin_mv = 0;
    esp_err_t ret = hal_adc_read_averaged(
        unit,
        channel,
        ADC_SAMPLE_COUNT,
        &raw,
        &pin_mv
    );

    if (ret != ESP_OK)
    {
        return ret;
    }

    if (pin_mv < ADC_MIN_VALID_MV || pin_mv > ADC_MAX_VALID_MV)
    {
        return ESP_ERR_INVALID_RESPONSE;
    }

    uint32_t sensor_mv = (uint32_t)((float)pin_mv * BOARD_MQ_DIVIDER_RATIO);
    float ratio = (float)sensor_mv / 5000.0f;
    if (ratio > 1.0f)
    {
        ratio = 1.0f;
    }

    reading->raw_adc = raw;
    reading->pin_mv = pin_mv;
    reading->sensor_mv = sensor_mv;
    reading->ratio = ratio;

    return ESP_OK;
}

esp_err_t mq135_init(void)
{
    esp_err_t ret = hal_adc_configure_channel(
        BOARD_MQ135_ADC_UNIT,
        BOARD_MQ135_ADC_CHANNEL
    );
    if (ret == ESP_OK)
    {
        gpio_pulldown_en(BOARD_MQ135_GPIO);
        mq135_ready = true;
    }
    return ret;
}

bool mq135_is_initialized(void)
{
    return mq135_ready;
}

esp_err_t mq135_read(mq_reading_t *reading)
{
    if (!mq135_ready)
    {
        return ESP_ERR_INVALID_STATE;
    }
    return read_mq_channel(BOARD_MQ135_ADC_UNIT, BOARD_MQ135_ADC_CHANNEL, reading);
}

esp_err_t mq4_init(void)
{
    esp_err_t ret = hal_adc_configure_channel(
        BOARD_MQ4_ADC_UNIT,
        BOARD_MQ4_ADC_CHANNEL
    );
    if (ret == ESP_OK)
    {
        gpio_pulldown_en(BOARD_MQ4_GPIO);
        mq4_ready = true;
    }
    return ret;
}

bool mq4_is_initialized(void)
{
    return mq4_ready;
}

esp_err_t mq4_read(mq_reading_t *reading)
{
    if (!mq4_ready)
    {
        return ESP_ERR_INVALID_STATE;
    }
    return read_mq_channel(BOARD_MQ4_ADC_UNIT, BOARD_MQ4_ADC_CHANNEL, reading);
}

esp_err_t soil_moisture_init(void)
{
    esp_err_t ret = hal_adc_configure_channel(
        BOARD_SOIL_ADC_UNIT,
        BOARD_SOIL_ADC_CHANNEL
    );
    if (ret == ESP_OK)
    {
        gpio_pulldown_en(BOARD_SOIL_GPIO);
        soil_ready = true;
    }
    return ret;
}

bool soil_moisture_is_initialized(void)
{
    return soil_ready;
}

esp_err_t soil_moisture_read(soil_reading_t *reading)
{
    if (!soil_ready)
    {
        return ESP_ERR_INVALID_STATE;
    }
    if (reading == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    uint32_t raw = 0;
    uint32_t mv = 0;
    esp_err_t ret = hal_adc_read_averaged(
        BOARD_SOIL_ADC_UNIT,
        BOARD_SOIL_ADC_CHANNEL,
        ADC_SAMPLE_COUNT,
        &raw,
        &mv
    );

    if (ret != ESP_OK)
    {
        return ret;
    }

    if (mv < ADC_MIN_VALID_MV || mv > ADC_MAX_VALID_MV)
    {
        return ESP_ERR_INVALID_RESPONSE;
    }

    float pct = 0.0f;
    if (mv <= SOIL_WET_MV)
    {
        pct = 100.0f;
    }
    else if (mv >= SOIL_DRY_MV)
    {
        pct = 0.0f;
    }
    else
    {
        pct = ((float)(SOIL_DRY_MV - mv) /
               (float)(SOIL_DRY_MV - SOIL_WET_MV)) * 100.0f;
    }

    reading->raw_adc = raw;
    reading->voltage_mv = mv;
    reading->moisture_pct = pct;

    return ESP_OK;
}
