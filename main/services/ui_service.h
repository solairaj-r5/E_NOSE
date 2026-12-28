#ifndef UI_SERVICE_H
#define UI_SERVICE_H

#include <stdbool.h>
#include "esp_err.h"

esp_err_t ui_service_init(void);
esp_err_t ui_service_start(bool start_in_bios);

#endif
