#include "dht11.h"
#include "board_config.h"

#include "driver/gpio.h"
#include "esp_timer.h"
#include "esp_rom_sys.h"
#include "esp_log.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "DHT11";

static bool dht11_initialized = false;
static portMUX_TYPE dht11_spinlock = portMUX_INITIALIZER_UNLOCKED;

static int wait_for_level(int expected_level, int64_t timeout_us)
{
    int64_t start = esp_timer_get_time();
    while (gpio_get_level(BOARD_DHT11_GPIO) != expected_level)
    {
        if ((esp_timer_get_time() - start) > timeout_us)
        {
            return -1;
        }
    }
    return (int)(esp_timer_get_time() - start);
}

esp_err_t dht11_init(void)
{
    gpio_config_t io_conf = {
        .pin_bit_mask = (1ULL << BOARD_DHT11_GPIO),
        .mode = GPIO_MODE_INPUT_OUTPUT_OD,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };

    esp_err_t ret = gpio_config(&io_conf);
    if (ret != ESP_OK)
    {
        return ret;
    }

    gpio_set_level(BOARD_DHT11_GPIO, 1);
    dht11_initialized = true;
    ESP_LOGI(TAG, "DHT11 initialized on GPIO%d", (int)BOARD_DHT11_GPIO);
    return ESP_OK;
}

bool dht11_is_initialized(void)
{
    return dht11_initialized;
}

esp_err_t dht11_read(dht11_reading_t *reading)
{
    if (!dht11_initialized)
    {
        return ESP_ERR_INVALID_STATE;
    }
    if (reading == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    uint8_t data[5] = {0};

    /* Host start signal: pull low >= 18 ms, then release high */
    gpio_set_level(BOARD_DHT11_GPIO, 0);
    vTaskDelay(pdMS_TO_TICKS(20));

    portENTER_CRITICAL(&dht11_spinlock);

    gpio_set_level(BOARD_DHT11_GPIO, 1);
    esp_rom_delay_us(30);

    /* Sensor response: ~80us low followed by ~80us high */
    if (wait_for_level(0, 100) < 0 ||
        wait_for_level(1, 100) < 0 ||
        wait_for_level(0, 100) < 0)
    {
        portEXIT_CRITICAL(&dht11_spinlock);
        return ESP_ERR_NOT_FOUND;
    }

    /* Read 40 bits (5 bytes) */
    for (int i = 0; i < 40; i++)
    {
        if (wait_for_level(1, 80) < 0)
        {
            portEXIT_CRITICAL(&dht11_spinlock);
            return ESP_ERR_TIMEOUT;
        }

        int high_us = wait_for_level(0, 100);
        if (high_us < 0)
        {
            portEXIT_CRITICAL(&dht11_spinlock);
            return ESP_ERR_TIMEOUT;
        }

        data[i / 8] <<= 1;
        if (high_us > 40)
        {
            data[i / 8] |= 1U;
        }
    }

    portEXIT_CRITICAL(&dht11_spinlock);

    uint8_t checksum = (uint8_t)(data[0] + data[1] + data[2] + data[3]);
    if (checksum != data[4])
    {
        return ESP_ERR_INVALID_CRC;
    }

    reading->humidity_pct = (float)data[0] + ((float)data[1] * 0.1f);
    reading->temperature_c = (float)data[2] + ((float)(data[3] & 0x7F) * 0.1f);
    if (data[3] & 0x80)
    {
        reading->temperature_c = -reading->temperature_c;
    }

    return ESP_OK;
}
