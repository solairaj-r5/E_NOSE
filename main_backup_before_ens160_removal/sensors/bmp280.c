#include "bmp280.h"
#include "hal_i2c.h"
#include "esp_log.h"

#include <math.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define BMP280_ADDR_PRIMARY       0x76
#define BMP280_ADDR_SECONDARY     0x77
#define BMP280_I2C_SPEED          100000

#define BMP280_REG_ID             0xD0
#define BMP280_REG_RESET          0xE0
#define BMP280_REG_STATUS         0xF3
#define BMP280_REG_CTRL_MEAS      0xF4
#define BMP280_REG_CONFIG         0xF5
#define BMP280_REG_DATA           0xF7
#define BMP280_REG_CALIB          0x88

#define BMP280_CHIP_ID            0x58
#define BMP280_RESET_VALUE        0xB6
#define BMP280_STATUS_IM_UPDATE   0x01

/* Normal mode, temperature oversampling x1, pressure oversampling x1 */
#define BMP280_CTRL_MEAS_NORMAL   0x27
/* Standby 1000 ms, IIR filter off, SPI 3-wire disabled */
#define BMP280_CONFIG_DEFAULT     0xA0

/* Bosch BMP280 datasheet operating range limits */
#define BMP280_TEMP_MIN_C         (-40.0f)
#define BMP280_TEMP_MAX_C         (85.0f)
#define BMP280_PRESS_MIN_HPA      (300.0f)
#define BMP280_PRESS_MAX_HPA      (1100.0f)

static const char *TAG = "BMP280";

static i2c_master_dev_handle_t device = NULL;
static bool initialized = false;
static uint8_t active_address = 0;

static uint16_t dig_T1;
static int16_t dig_T2;
static int16_t dig_T3;

static uint16_t dig_P1;
static int16_t dig_P2;
static int16_t dig_P3;
static int16_t dig_P4;
static int16_t dig_P5;
static int16_t dig_P6;
static int16_t dig_P7;
static int16_t dig_P8;
static int16_t dig_P9;

static uint16_t read_u16(const uint8_t *data)
{
    return (uint16_t)data[0] |
           ((uint16_t)data[1] << 8);
}

static int16_t read_s16(const uint8_t *data)
{
    return (int16_t)read_u16(data);
}

static esp_err_t bmp280_read_calibration(void)
{
    uint8_t data[24] = {0};

    esp_err_t ret = hal_i2c_read_register(
        device,
        BMP280_REG_CALIB,
        data,
        sizeof(data)
    );

    if (ret != ESP_OK)
    {
        return ret;
    }

    dig_T1 = read_u16(&data[0]);
    dig_T2 = read_s16(&data[2]);
    dig_T3 = read_s16(&data[4]);

    dig_P1 = read_u16(&data[6]);
    dig_P2 = read_s16(&data[8]);
    dig_P3 = read_s16(&data[10]);
    dig_P4 = read_s16(&data[12]);
    dig_P5 = read_s16(&data[14]);
    dig_P6 = read_s16(&data[16]);
    dig_P7 = read_s16(&data[18]);
    dig_P8 = read_s16(&data[20]);
    dig_P9 = read_s16(&data[22]);

    if (dig_T1 == 0 || dig_P1 == 0 ||
        dig_T1 == 0xFFFF || dig_P1 == 0xFFFF)
    {
        ESP_LOGE(TAG, "Invalid calibration coefficients (T1=%u, P1=%u)",
                 (unsigned int)dig_T1, (unsigned int)dig_P1);
        return ESP_ERR_INVALID_RESPONSE;
    }

    ESP_LOGI(TAG, "Factory calibration loaded");
    return ESP_OK;
}

void bmp280_deinit(void)
{
    if (device != NULL)
    {
        hal_i2c_remove_device(device);
        device = NULL;
    }
    initialized = false;
    active_address = 0;
}

esp_err_t bmp280_init(void)
{
    if (initialized && device != NULL)
    {
        return ESP_OK;
    }

    bmp280_deinit();

    if (!hal_i2c_is_initialized())
    {
        ESP_LOGE(TAG, "BIOS I2C HAL is not initialized");
        return ESP_ERR_INVALID_STATE;
    }

    uint8_t address = BMP280_ADDR_PRIMARY;
    esp_err_t ret = hal_i2c_probe(address);

    if (ret != ESP_OK)
    {
        address = BMP280_ADDR_SECONDARY;
        ret = hal_i2c_probe(address);

        if (ret != ESP_OK)
        {
            ESP_LOGE(TAG, "BMP280 not detected at 0x76 or 0x77");
            return ESP_ERR_NOT_FOUND;
        }
    }

    ESP_LOGI(TAG, "Device detected at 0x%02X", (unsigned int)address);

    ret = hal_i2c_add_device(
        address,
        BMP280_I2C_SPEED,
        &device
    );

    if (ret != ESP_OK)
    {
        return ret;
    }

    uint8_t chip_id = 0;
    ret = hal_i2c_read_register(
        device,
        BMP280_REG_ID,
        &chip_id,
        1
    );

    if (ret != ESP_OK)
    {
        goto fail;
    }

    ESP_LOGI(TAG, "Chip ID: 0x%02X", (unsigned int)chip_id);

    if (chip_id != BMP280_CHIP_ID)
    {
        ESP_LOGE(TAG, "Unexpected chip ID 0x%02X (expected 0x%02X)",
                 (unsigned int)chip_id, (unsigned int)BMP280_CHIP_ID);
        ret = ESP_ERR_INVALID_RESPONSE;
        goto fail;
    }

    ret = hal_i2c_write_register(
        device,
        BMP280_REG_RESET,
        BMP280_RESET_VALUE
    );

    if (ret != ESP_OK)
    {
        goto fail;
    }

    vTaskDelay(pdMS_TO_TICKS(20) + 1);

    bool ready = false;
    for (int i = 0; i < 20; i++)
    {
        uint8_t status = 0;
        ret = hal_i2c_read_register(
            device,
            BMP280_REG_STATUS,
            &status,
            1
        );

        if (ret != ESP_OK)
        {
            goto fail;
        }

        if ((status & BMP280_STATUS_IM_UPDATE) == 0)
        {
            ready = true;
            break;
        }

        vTaskDelay(pdMS_TO_TICKS(10) + 1);
    }

    if (!ready)
    {
        ret = ESP_ERR_TIMEOUT;
        goto fail;
    }

    ret = bmp280_read_calibration();
    if (ret != ESP_OK)
    {
        goto fail;
    }

    ret = hal_i2c_write_register(
        device,
        BMP280_REG_CONFIG,
        BMP280_CONFIG_DEFAULT
    );
    if (ret != ESP_OK)
    {
        goto fail;
    }

    ret = hal_i2c_write_register(
        device,
        BMP280_REG_CTRL_MEAS,
        BMP280_CTRL_MEAS_NORMAL
    );
    if (ret != ESP_OK)
    {
        goto fail;
    }

    vTaskDelay(pdMS_TO_TICKS(30) + 1);

    active_address = address;
    initialized = true;

    ESP_LOGI(TAG, "BMP280 initialized successfully at 0x%02X", (unsigned int)active_address);
    return ESP_OK;

fail:
    ESP_LOGE(TAG, "Initialization failed: %s", esp_err_to_name(ret));
    bmp280_deinit();
    return ret;
}

esp_err_t bmp280_read(bmp280_reading_t *reading)
{
    if (reading == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    if (!initialized || device == NULL)
    {
        return ESP_ERR_INVALID_STATE;
    }

    uint8_t data[6] = {0};

    esp_err_t ret = hal_i2c_read_register(
        device,
        BMP280_REG_DATA,
        data,
        sizeof(data)
    );

    if (ret != ESP_OK)
    {
        return ret;
    }

    int32_t adc_p =
        ((int32_t)data[0] << 12) |
        ((int32_t)data[1] << 4) |
        ((int32_t)data[2] >> 4);

    int32_t adc_t =
        ((int32_t)data[3] << 12) |
        ((int32_t)data[4] << 4) |
        ((int32_t)data[5] >> 4);

    /* 0x80000 indicates measurement skipped / invalid reset output */
    if (adc_t == 0x80000 || adc_p == 0x80000 || adc_t == 0 || adc_p == 0)
    {
        return ESP_ERR_INVALID_RESPONSE;
    }

    /* Official Bosch BMP280 floating-point compensation formula */
    double var1 =
        ((double)adc_t / 16384.0 - (double)dig_T1 / 1024.0) *
        (double)dig_T2;

    double var2 =
        ((double)adc_t / 131072.0 - (double)dig_T1 / 8192.0);

    var2 = var2 * var2 * (double)dig_T3;

    double t_fine = var1 + var2;
    double temperature = t_fine / 5120.0;

    var1 = t_fine / 2.0 - 64000.0;
    var2 = var1 * var1 * (double)dig_P6 / 32768.0;
    var2 += var1 * (double)dig_P5 * 2.0;
    var2 = var2 / 4.0 + (double)dig_P4 * 65536.0;

    var1 =
        ((double)dig_P3 * var1 * var1 / 524288.0 +
         (double)dig_P2 * var1) / 524288.0;

    var1 = (1.0 + var1 / 32768.0) * (double)dig_P1;

    if (var1 == 0.0)
    {
        return ESP_ERR_INVALID_RESPONSE;
    }

    double pressure = 1048576.0 - (double)adc_p;
    pressure = (pressure - var2 / 4096.0) * 6250.0 / var1;

    var1 = (double)dig_P9 * pressure * pressure / 2147483648.0;
    var2 = pressure * (double)dig_P8 / 32768.0;

    pressure += (var1 + var2 + (double)dig_P7) / 16.0;

    float temp_c = (float)temperature;
    float press_pa = (float)pressure;
    float press_hpa = (float)(pressure / 100.0);

    if (!isfinite(temp_c) || !isfinite(press_pa) || !isfinite(press_hpa) ||
        temp_c < BMP280_TEMP_MIN_C || temp_c > BMP280_TEMP_MAX_C ||
        press_hpa < BMP280_PRESS_MIN_HPA || press_hpa > BMP280_PRESS_MAX_HPA)
    {
        return ESP_ERR_INVALID_RESPONSE;
    }

    reading->temperature_c = temp_c;
    reading->pressure_pa = press_pa;
    reading->pressure_hpa = press_hpa;

    return ESP_OK;
}

bool bmp280_is_initialized(void)
{
    return initialized;
}

uint8_t bmp280_get_address(void)
{
    return active_address;
}
