#ifndef HEALTH_MONITOR_H
#define HEALTH_MONITOR_H

#include <stdint.h>
#include <stdbool.h>

#include "esp_err.h"
#include "system_types.h"

/* ================= INITIALIZATION ================= */

esp_err_t health_monitor_init(void);

esp_err_t health_monitor_start(void);

/* ================= MODULE STATE MANAGEMENT ================= */

esp_err_t health_monitor_set_state(
    module_id_t module,
    module_state_t state
);

/* ================= HEARTBEAT MANAGEMENT ================= */

esp_err_t health_monitor_heartbeat(
    module_id_t module
);

/* ================= ERROR MANAGEMENT ================= */

esp_err_t health_monitor_report_error(
    module_id_t module,
    esp_err_t error
);

/* ================= RECOVERY MANAGEMENT ================= */

esp_err_t health_monitor_record_recovery(
    module_id_t module
);

/* ================= HEALTH INFORMATION ================= */

esp_err_t health_monitor_get_health(
    module_id_t module,
    module_health_t *health
);

bool health_monitor_is_healthy(
    module_id_t module
);

/* ================= STATE INFORMATION ================= */

const char *health_monitor_get_state_name(
    module_state_t state
);

/* ================= SYSTEM DIAGNOSTICS ================= */

void health_monitor_print_status(void);

#endif
