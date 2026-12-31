#include "ens160.h"
#include "hal_i2c.h"
#include "board_config.h"
#include "esp_log.h"

#include <math.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "ENS160";

/* ENS160 Registers (Datasheet v1.3) */
#define ENS160_REG_PART_ID       0x00
#define ENS160_REG_OPMODE        0x10
#define ENS160_REG_TEMP_IN       0x13
#define ENS160_REG_RH_IN         0x15
#define ENS160_REG_DEVICE_STATUS 0x20
#define ENS160_REG_DATA_AQI      0x21
#define ENS160_REG_DATA_TVOC     0x22
#define ENS160_REG_DATA_ECO2     0x24
#define ENS160_REG_GPR_READ      0x48

#define ENS160_EXPECTED_PART_ID  0x0160
#define ENS160_OPMODE_DEEP_SLEEP 0x00
#define ENS160_OPMODE_IDLE       0x01
#define ENS160_OPMODE_STANDARD   0x02
#define ENS160_OPMODE_RESET      0xF0

#define ENS160_STATUS_NEWGPR     (1U << 0)
#define ENS160_STATUS_NEWDAT     (1U << 1)
#define ENS160_STATUS_STATAS     (1U << 7)

static i2c_master_dev_handle_t ens160_dev = NULL;
static bool ens160_initialized = false;

void ens160_deinit(void)
{
    if (ens160_dev != NULL)
    {
        hal_i2c_remove_device(ens160_dev);
        ens160_dev = NULL;
    }
    ens160_initialized = false;
}

static esp_err_t try_bind_address(uint8_t addr)
{
    if (hal_i2c_probe(addr) != ESP_OK)
    {
        return ESP_ERR_NOT_FOUND;
    }

    i2c_master_dev_handle_t dev = NULL;
    esp_err_t ret = hal_i2c_add_device(addr, 100000, &dev);
    if (ret != ESP_OK)
    {
        return ret;
    }

    uint8_t id_buf[2] = {0};
    ret = hal_i2c_read_register(dev, ENS160_REG_PART_ID, id_buf, 2);
    if (ret != ESP_OK)
    {
        hal_i2c_remove_device(dev);
        return ret;
    }

    uint16_t part_id = (uint16_t)id_buf[0] | ((uint16_t)id_buf[1] << 8);
    if (part_id != ENS160_EXPECTED_PART_ID)
    {
        ESP_LOGW(TAG, "Device at 0x%02X has PART_ID 0x%04X (not ENS160)", addr, part_id);
        hal_i2c_remove_device(dev);
        return ESP_ERR_INVALID_RESPONSE;
    }

    ens160_dev = dev;
    ESP_LOGI(TAG, "ENS160 verified at I2C address 0x%02X (PART_ID=0x%04X)", addr, part_id);
    return ESP_OK;
}

esp_err_t ens160_init(void)
{
    if (ens160_initialized && ens160_dev != NULL)
    {
        return ESP_OK;
    }
    if (!hal_i2c_is_initialized())
    {
        return ESP_ERR_INVALID_STATE;
    }

    ens160_deinit();

    esp_err_t ret = try_bind_address(BOARD_ENS160_ADDR_PRIMARY);
    if (ret != ESP_OK)
    {
        return ESP_ERR_NOT_FOUND;
    }

    ret = hal_i2c_write_register(ens160_dev, ENS160_REG_OPMODE, ENS160_OPMODE_RESET);
    if (ret != ESP_OK)
    {
        ens160_deinit();
        return ret;
    }
    vTaskDelay(pdMS_TO_TICKS(25));

    ret = hal_i2c_write_register(ens160_dev, ENS160_REG_OPMODE, ENS160_OPMODE_STANDARD);
    if (ret != ESP_OK)
    {
        ens160_deinit();
        return ret;
    }
    vTaskDelay(pdMS_TO_TICKS(20));

    uint8_t status = 0;
    ret = hal_i2c_read_register(ens160_dev, ENS160_REG_DEVICE_STATUS, &status, 1);
    if (ret != ESP_OK)
    {
        ens160_deinit();
        return ret;
    }

    ens160_initialized = true;
    ESP_LOGI(TAG, "ENS160 initialized in STANDARD mode (status=0x%02X)", status);
    return ESP_OK;
}

esp_err_t ens160_get_opmode(uint8_t *opmode)
{
    if (!ens160_is_initialized())
    {
        return ESP_ERR_INVALID_STATE;
    }
    if (opmode == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    uint8_t mode_reg = 0;
    esp_err_t ret = hal_i2c_read_register(ens160_dev, ENS160_REG_OPMODE, &mode_reg, 1);
    if (ret != ESP_OK)
    {
        ens160_deinit();
        return ret;
    }

    *opmode = mode_reg;
    return ESP_OK;
}

bool ens160_is_initialized(void)
{
    return ens160_initialized && (ens160_dev != NULL);
}

esp_err_t ens160_set_env_compensation(float temperature_c, float humidity_pct)
{
    if (!ens160_is_initialized())
    {
        return ESP_ERR_INVALID_STATE;
    }
    if (!isfinite(temperature_c) || !isfinite(humidity_pct))
    {
        return ESP_ERR_INVALID_ARG;
    }
    if (temperature_c < -40.0f || temperature_c > 85.0f ||
        humidity_pct < 0.0f || humidity_pct > 100.0f)
    {
        return ESP_ERR_INVALID_ARG;
    }

    uint16_t temp_raw = (uint16_t)((temperature_c + 273.15f) * 64.0f);
    uint8_t temp_cmd[3] = {
        ENS160_REG_TEMP_IN,
        (uint8_t)(temp_raw & 0xFF),
        (uint8_t)((temp_raw >> 8) & 0xFF)
    };

    uint16_t rh_raw = (uint16_t)(humidity_pct * 512.0f);
    uint8_t rh_cmd[3] = {
        ENS160_REG_RH_IN,
        (uint8_t)(rh_raw & 0xFF),
        (uint8_t)((rh_raw >> 8) & 0xFF)
    };

    esp_err_t ret = hal_i2c_write(ens160_dev, temp_cmd, sizeof(temp_cmd));
    if (ret != ESP_OK)
    {
        return ret;
    }
    return hal_i2c_write(ens160_dev, rh_cmd, sizeof(rh_cmd));
}

esp_err_t ens160_read(ens160_reading_t *reading)
{
    if (!ens160_is_initialized())
    {
        return ESP_ERR_INVALID_STATE;
    }
    if (reading == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    *reading = (ens160_reading_t){0};

    uint8_t status = 0;
    esp_err_t ret = hal_i2c_read_register(ens160_dev, ENS160_REG_DEVICE_STATUS, &status, 1);
    if (ret != ESP_OK)
    {
        ens160_deinit();
        return ret;
    }

    uint8_t mode_reg = (status & ENS160_STATUS_STATAS) ? ENS160_OPMODE_STANDARD : ENS160_OPMODE_IDLE;
    if (hal_i2c_read_register(ens160_dev, ENS160_REG_OPMODE, &mode_reg, 1) != ESP_OK)
    {
        ens160_deinit();
        return ESP_FAIL;
    }

    reading->validity = (status >> 2) & 0x03;
    reading->opmode = mode_reg;
    reading->data_ready = ((status & ENS160_STATUS_NEWDAT) != 0);
    reading->gpr_ready = ((status & ENS160_STATUS_NEWGPR) != 0);

    if (reading->gpr_ready)
    {
        uint8_t gpr[8] = {0};
        if (hal_i2c_read_register(ens160_dev, ENS160_REG_GPR_READ, gpr, sizeof(gpr)) == ESP_OK)
        {
            reading->rs1_raw = (uint16_t)gpr[0] | ((uint16_t)gpr[1] << 8);
            reading->rs4_raw = (uint16_t)gpr[6] | ((uint16_t)gpr[7] << 8);
            reading->rs4_ohms = powf(2.0f, (float)reading->rs4_raw / 2048.0f);
            reading->raw_rs_available = true;
        }
    }

    /* NEWDAT == 0 is a normal polling cadence state (1 Hz), not an error */
    if (!reading->data_ready)
    {
        return ESP_OK;
    }

    uint8_t raw[5] = {0};
    ret = hal_i2c_read_register(ens160_dev, ENS160_REG_DATA_AQI, raw, sizeof(raw));
    if (ret != ESP_OK)
    {
        ens160_deinit();
        return ret;
    }

    reading->aqi = raw[0] & 0x07;
    reading->tvoc_ppb = (uint16_t)raw[1] | ((uint16_t)raw[2] << 8);
    reading->eco2_ppm = (uint16_t)raw[3] | ((uint16_t)raw[4] << 8);

    return ESP_OK;
}
