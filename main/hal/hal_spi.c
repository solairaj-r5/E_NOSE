#include "hal_spi.h"
#include "board_config.h"

#include "esp_log.h"
#include "esp_lcd_spd2010.h"

static const char *TAG = "HAL_SPI";

static bool spi_initialized = false;

/*
 * Calculate the maximum LCD transfer size.
 */

size_t hal_spi_get_max_transfer_size(void)
{
    return (size_t)BOARD_LCD_H_RES *
           BOARD_LCD_BUFFER_LINES *
           (BOARD_LCD_BPP / 8);
}

/*
 * Initialize the LCD QSPI bus.
 */

esp_err_t hal_spi_init(void)
{
    if (spi_initialized)
    {
        ESP_LOGI(TAG, "SPI bus already initialized");

        return ESP_OK;
    }

    ESP_LOGI(TAG, "Initializing LCD QSPI bus");

    const spi_bus_config_t bus_config =
        SPD2010_PANEL_BUS_QSPI_CONFIG(
            BOARD_LCD_CLK,
            BOARD_LCD_D0,
            BOARD_LCD_D1,
            BOARD_LCD_D2,
            BOARD_LCD_D3,
            hal_spi_get_max_transfer_size()
        );

    esp_err_t ret = spi_bus_initialize(
        BOARD_LCD_SPI_HOST,
        &bus_config,
        SPI_DMA_CH_AUTO
    );

    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "QSPI initialization failed: %s",
                 esp_err_to_name(ret));

        return ret;
    }

    spi_initialized = true;

    ESP_LOGI(TAG, "QSPI bus initialized successfully");

    ESP_LOGI(TAG, "Using official SPD2010 QSPI configuration");

    ESP_LOGI(TAG, "Maximum transfer size: %u bytes",
             (unsigned int)hal_spi_get_max_transfer_size());

    return ESP_OK;
}

/*
 * Check SPI initialization status.
 */

bool hal_spi_is_initialized(void)
{
    return spi_initialized;
}

/*
 * Return the configured SPI host.
 */

spi_host_device_t hal_spi_get_host(void)
{
    return BOARD_LCD_SPI_HOST;
}
