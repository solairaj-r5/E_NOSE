#ifndef ERROR_MANAGER_H
#define ERROR_MANAGER_H

#include <stdint.h>
#include <stdbool.h>

#include "esp_err.h"
#include "system_types.h"

/* ================= INITIALIZATION ================= */

esp_err_t error_manager_init(void);

/* ================= ERROR MANAGEMENT ================= */

void error_manager_report(
    module_id_t module,
    esp_err_t error,
    const char *message
);

void error_manager_clear(module_id_t module);

/* ================= ERROR INFORMATION ================= */

esp_err_t error_manager_get_last_error(
    module_id_t module
);

uint32_t error_manager_get_count(
    module_id_t module
);

bool error_manager_has_error(
    module_id_t module
);

/* ================= MODULE INFORMATION ================= */

const char *error_manager_get_module_name(
    module_id_t module
);

#endif
