#ifndef APP_H
#define APP_H

#include <stdbool.h>
#include "esp_err.h"

/* ================= APPLICATION INITIALIZATION ================= */

esp_err_t app_init(void);

/* ================= APPLICATION START ================= */

esp_err_t app_start(void);

/* ================= APPLICATION EXECUTION ================= */

void app_run(void);

/* ================= APPLICATION STATUS ================= */

bool app_is_running(void);

#endif
