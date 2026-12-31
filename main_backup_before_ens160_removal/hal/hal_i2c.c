#include "hal_i2c.h"
#include "board_config.h"
#include "app_config.h"

#include "esp_log.h"

static const char *TAG = "HAL_I2C";

static i2c_master_bus_handle_t i2c_bus = NULL;

/*
 * Initialize the I2C master bus.
 */

esp_err_t hal_i2c_init(void)
{
    if (i2c_bus != NULL)
    {
        ESP_LOGI(TAG, "I2C bus already initialized");

        return ESP_OK;
    }

    ESP_LOGI(TAG, "Initializing I2C master bus");

    i2c_master_bus_config_t bus_config = {
        .i2c_port = BOARD_I2C_PORT,
        .sda_io_num = BOARD_I2C_SDA,
        .scl_io_num = BOARD_I2C_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = BOARD_I2C_GLITCH_COUNT,
        .flags.enable_internal_pullup = BOARD_I2C_PULLUP
    };

    esp_err_t ret = i2c_new_master_bus(
        &bus_config,
        &i2c_bus
    );

    if (ret != ESP_OK)
    {
        i2c_bus = NULL;

        ESP_LOGE(TAG, "I2C initialization failed: %s",
                 esp_err_to_name(ret));

        return ret;
    }

    ESP_LOGI(TAG, "I2C bus initialized successfully");
    ESP_LOGI(TAG, "SDA GPIO: %d", BOARD_I2C_SDA);
    ESP_LOGI(TAG, "SCL GPIO: %d", BOARD_I2C_SCL);
    ESP_LOGI(TAG, "Timeout: %d ms", I2C_TIMEOUT_MS);

    return ESP_OK;
}

/*
 * Check initialization status.
 */

bool hal_i2c_is_initialized(void)
{
    return i2c_bus != NULL;
}

/*
 * Return the I2C bus handle.
 */

i2c_master_bus_handle_t hal_i2c_get_bus(void)
{
    return i2c_bus;
}

/*
 * Check whether an I2C device responds.
 */

esp_err_t hal_i2c_probe(uint8_t address)
{
    if (i2c_bus == NULL)
    {
        return ESP_ERR_INVALID_STATE;
    }

    if (address < 0x08 || address > 0x77)
    {
        return ESP_ERR_INVALID_ARG;
    }

    return i2c_master_probe(
        i2c_bus,
        address,
        I2C_TIMEOUT_MS
    );
}

/*
 * Register a device on the I2C bus.
 */

esp_err_t hal_i2c_add_device(
    uint8_t address,
    uint32_t clock_speed_hz,
    i2c_master_dev_handle_t *device
)
{
    if (device == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    *device = NULL;

    if (i2c_bus == NULL)
    {
        return ESP_ERR_INVALID_STATE;
    }

    if (address < 0x08 || address > 0x77 ||
        clock_speed_hz == 0 ||
        clock_speed_hz > 400000)
    {
        return ESP_ERR_INVALID_ARG;
    }

    i2c_device_config_t device_config = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = address,
        .scl_speed_hz = clock_speed_hz
    };

    esp_err_t ret = i2c_master_bus_add_device(
        i2c_bus,
        &device_config,
        device
    );

    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Device registration failed: 0x%02X",
                 (unsigned int)address);

        return ret;
    }

    ESP_LOGI(TAG, "Device registered: 0x%02X",
             (unsigned int)address);

    return ESP_OK;
}

/*
 * Remove a registered device.
 */

esp_err_t hal_i2c_remove_device(
    i2c_master_dev_handle_t device
)
{
    if (device == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    return i2c_master_bus_rm_device(device);
}

/*
 * Transmit data to a device.
 */

esp_err_t hal_i2c_write(
    i2c_master_dev_handle_t device,
    const uint8_t *data,
    size_t length
)
{
    if (device == NULL ||
        data == NULL ||
        length == 0)
    {
        return ESP_ERR_INVALID_ARG;
    }

    return i2c_master_transmit(
        device,
        data,
        length,
        I2C_TIMEOUT_MS
    );
}

/*
 * Receive data from a device.
 */

esp_err_t hal_i2c_read(
    i2c_master_dev_handle_t device,
    uint8_t *data,
    size_t length
)
{
    if (device == NULL ||
        data == NULL ||
        length == 0)
    {
        return ESP_ERR_INVALID_ARG;
    }

    return i2c_master_receive(
        device,
        data,
        length,
        I2C_TIMEOUT_MS
    );
}

/*
 * Combined write and read transaction.
 */

esp_err_t hal_i2c_write_read(
    i2c_master_dev_handle_t device,
    const uint8_t *write_data,
    size_t write_length,
    uint8_t *read_data,
    size_t read_length
)
{
    if (device == NULL ||
        write_data == NULL ||
        read_data == NULL ||
        write_length == 0 ||
        read_length == 0)
    {
        return ESP_ERR_INVALID_ARG;
    }

    return i2c_master_transmit_receive(
        device,
        write_data,
        write_length,
        read_data,
        read_length,
        I2C_TIMEOUT_MS
    );
}

/*
 * Write a single device register.
 */

esp_err_t hal_i2c_write_register(
    i2c_master_dev_handle_t device,
    uint8_t reg,
    uint8_t value
)
{
    uint8_t buffer[2] = {
        reg,
        value
    };

    return hal_i2c_write(
        device,
        buffer,
        sizeof(buffer)
    );
}

/*
 * Read one or more device registers.
 */

esp_err_t hal_i2c_read_register(
    i2c_master_dev_handle_t device,
    uint8_t reg,
    uint8_t *data,
    size_t length
)
{
    return hal_i2c_write_read(
        device,
        &reg,
        1,
        data,
        length
    );
}
