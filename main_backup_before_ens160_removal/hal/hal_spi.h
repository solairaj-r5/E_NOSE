#ifndef HAL_SPI_H
#define HAL_SPI_H

#include <stdbool.h>
#include <stddef.h>

#include "esp_err.h"
#include "driver/spi_master.h"

/*
 * Initialize the LCD QSPI bus.
 */
esp_err_t hal_spi_init(void);

/*
 * Check SPI initialization status.
 */
bool hal_spi_is_initialized(void);

/*
 * Return the configured SPI host.
 */
spi_host_device_t hal_spi_get_host(void);

/*
 * Return the maximum SPI transfer size.
 */
size_t hal_spi_get_max_transfer_size(void);

#endif
