#ifndef DHT11_H
#define DHT11_H

#include <stdbool.h>
#include "esp_err.h"

typedef struct
{
    float temperature_c;
    float humidity_pct;
} dht11_reading_t;

esp_err_t dht11_init(void);
esp_err_t dht11_read(dht11_reading_t *reading);
bool dht11_is_initialized(void);

#endif
