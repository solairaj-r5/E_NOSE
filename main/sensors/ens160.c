#include "ens160.h"
#include "hal_i2c.h"
#include "board_config.h"

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define ENS160_REG_PART_ID       0x00
#define ENS160_REG_OPMODE        0x10
#define ENS160_REG_DEVICE_STATUS 0x20
#define ENS160_REG_DATA_AQI      0x21

#define ENS160_PART_ID           0x0160

#define ENS160_OPMODE_IDLE       0x01
#define ENS160_OPMODE_STANDARD   0x02

#define ENS160_STATUS_ERROR      (1U << 6)
#define ENS160_STATUS_VALIDITY   (3U << 2)
#define ENS160_STATUS_NEWDAT     (1U << 1)

static const char *TAG = "ENS160";

static i2c_master_dev_handle_t device = NULL;
static bool initialized = false;
static uint8_t active_address = 0;

static uint32_t status_log_counter = 0;

void ens160_deinit(void)
{
    if (device != NULL)
    {
        hal_i2c_remove_device(device);
        device = NULL;
    }

    initialized = false;
    active_address = 0;
    status_log_counter = 0;
}

esp_err_t ens160_init(void)
{
    if (initialized && device != NULL)
    {
        return ESP_OK;
    }

    ens160_deinit();

    if (!hal_i2c_is_initialized())
    {
        ESP_LOGE(TAG, "BIOS I2C HAL is not initialized");
        return ESP_ERR_INVALID_STATE;
    }

    esp_err_t ret = hal_i2c_probe(BOARD_ENS160_I2C_ADDR);

    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "ENS160 not detected at 0x%02X",
                 BOARD_ENS160_I2C_ADDR);
        return ESP_ERR_NOT_FOUND;
    }

    ret = hal_i2c_add_device(
        BOARD_ENS160_I2C_ADDR,
        BOARD_ENS160_I2C_SPEED,
        &device
    );

    if (ret != ESP_OK)
    {
        device = NULL;
        return ret;
    }

    uint8_t part_id_data[2] = {0};

    ret = hal_i2c_read_register(
        device,
        ENS160_REG_PART_ID,
        part_id_data,
        sizeof(part_id_data)
    );

    if (ret != ESP_OK)
    {
        goto fail;
    }

    uint16_t part_id =
        (uint16_t)part_id_data[0] |
        ((uint16_t)part_id_data[1] << 8);

    ESP_LOGI(TAG, "PART_ID: 0x%04X", (unsigned int)part_id);

    if (part_id != ENS160_PART_ID)
    {
        ESP_LOGE(TAG, "Unexpected PART_ID");
        ret = ESP_ERR_INVALID_RESPONSE;
        goto fail;
    }

    /* Enter IDLE mode before enabling gas sensing. */
    ret = hal_i2c_write_register(
        device,
        ENS160_REG_OPMODE,
        ENS160_OPMODE_IDLE
    );

    if (ret != ESP_OK)
    {
        goto fail;
    }

    vTaskDelay(pdMS_TO_TICKS(10) + 1);

    /* Enable STANDARD gas sensing mode. */
    ret = hal_i2c_write_register(
        device,
        ENS160_REG_OPMODE,
        ENS160_OPMODE_STANDARD
    );

    if (ret != ESP_OK)
    {
        goto fail;
    }

    vTaskDelay(pdMS_TO_TICKS(10) + 1);

    active_address = BOARD_ENS160_I2C_ADDR;
    initialized = true;

    ESP_LOGI(TAG, "ENS160 initialized at 0x%02X",
             active_address);

    return ESP_OK;

fail:
    ESP_LOGE(TAG, "Initialization failed: %s",
             esp_err_to_name(ret));

    ens160_deinit();
    return ret;
}

esp_err_t ens160_read(ens160_reading_t *reading)
{
    if (reading == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    if (!initialized || device == NULL)
    {
        return ESP_ERR_INVALID_STATE;
    }

    uint8_t status = 0;

    esp_err_t ret = hal_i2c_read_register(
        device,
        ENS160_REG_DEVICE_STATUS,
        &status,
        1
    );

    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "DEVICE_STATUS read failed: %s",
                 esp_err_to_name(ret));
        return ret;
    }

    uint8_t validity =
        (status & ENS160_STATUS_VALIDITY) >> 2;

    uint8_t opmode = 0;

    ret = hal_i2c_read_register(
        device,
        ENS160_REG_OPMODE,
        &opmode,
        1
    );

    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "OPMODE read failed: %s",
                 esp_err_to_name(ret));
        return ret;
    }

    /* Publish real diagnostic register values. */
    reading->opmode = opmode;
    reading->validity = validity;

    /* Resistance readings are not implemented yet. */
    reading->raw_rs_available = false;
    reading->rs1_raw = 0;
    reading->rs4_ohms = 0.0f;

    /*
     * Log status periodically while waiting.
     * This helps identify why measurements are unavailable.
     */
    status_log_counter++;

    if ((status_log_counter % 20U) == 1U)
    {
        ESP_LOGI(
            TAG,
            "STATUS=0x%02X | OPMODE=0x%02X | VALIDITY=%u | NEWDAT=%u | ERROR=%u",
            status,
            opmode,
            validity,
            (status & ENS160_STATUS_NEWDAT) ? 1U : 0U,
            (status & ENS160_STATUS_ERROR) ? 1U : 0U
        );
    }

    if (status & ENS160_STATUS_ERROR)
    {
        ESP_LOGE(TAG, "ENS160 reports a device error");
        return ESP_ERR_INVALID_RESPONSE;
    }

    /*
     * VALIDITY:
     * 0 = Normal operation
     * 1 = Warm-up
     * 2 = Initial start-up
     * 3 = Invalid output
     */
    if (validity == 1 || validity == 2)
    {
        return ESP_ERR_INVALID_STATE;
    }

    if (validity == 3)
    {
        ESP_LOGW(TAG, "ENS160 reports invalid output");
        return ESP_ERR_INVALID_RESPONSE;
    }

    if ((status & ENS160_STATUS_NEWDAT) == 0)
    {
        return ESP_ERR_INVALID_STATE;
    }

    uint8_t data[5] = {0};

    ret = hal_i2c_read_register(
        device,
        ENS160_REG_DATA_AQI,
        data,
        sizeof(data)
    );

    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Measurement data read failed: %s",
                 esp_err_to_name(ret));
        return ret;
    }

    uint8_t aqi = data[0] & 0x07;

    uint16_t tvoc =
        (uint16_t)data[1] |
        ((uint16_t)data[2] << 8);

    uint16_t eco2 =
        (uint16_t)data[3] |
        ((uint16_t)data[4] << 8);

    if (aqi < 1 || aqi > 5)
    {
        ESP_LOGW(TAG, "Invalid AQI value: %u", aqi);
        return ESP_ERR_INVALID_RESPONSE;
    }

    reading->aqi = aqi;
    reading->tvoc_ppb = tvoc;
    reading->eco2_ppm = eco2;

    ESP_LOGI(
        TAG,
        "Measurement: AQI=%u | TVOC=%u ppb | eCO2=%u ppm",
        aqi,
        tvoc,
        eco2
    );

    return ESP_OK;
}

bool ens160_is_initialized(void)
{
    return initialized;
}

uint8_t ens160_get_address(void)
{
    return active_address;
}