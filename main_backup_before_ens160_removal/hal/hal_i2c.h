#ifndef HAL_I2C_H
#define HAL_I2C_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#include "esp_err.h"
#include "driver/i2c_master.h"

esp_err_t hal_i2c_init(void);

bool hal_i2c_is_initialized(void);

i2c_master_bus_handle_t hal_i2c_get_bus(void);

esp_err_t hal_i2c_probe(uint8_t address);

esp_err_t hal_i2c_add_device(
    uint8_t address,
    uint32_t clock_speed_hz,
    i2c_master_dev_handle_t *device
);

esp_err_t hal_i2c_remove_device(
    i2c_master_dev_handle_t device
);

esp_err_t hal_i2c_write(
    i2c_master_dev_handle_t device,
    const uint8_t *data,
    size_t length
);

esp_err_t hal_i2c_read(
    i2c_master_dev_handle_t device,
    uint8_t *data,
    size_t length
);

esp_err_t hal_i2c_write_read(
    i2c_master_dev_handle_t device,
    const uint8_t *write_data,
    size_t write_length,
    uint8_t *read_data,
    size_t read_length
);

esp_err_t hal_i2c_write_register(
    i2c_master_dev_handle_t device,
    uint8_t reg,
    uint8_t value
);

esp_err_t hal_i2c_read_register(
    i2c_master_dev_handle_t device,
    uint8_t reg,
    uint8_t *data,
    size_t length
);

#endif
