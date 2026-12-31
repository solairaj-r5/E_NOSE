#ifndef SYSTEM_MANAGER_H
#define SYSTEM_MANAGER_H

#include <stdbool.h>
#include "esp_err.h"
#include "system_types.h"

/* ================= SYSTEM STATES ================= */

typedef enum
{
    SYSTEM_NOT_INITIALIZED = 0,
    SYSTEM_INITIALIZING,
    SYSTEM_READY,
    SYSTEM_RUNNING,
    SYSTEM_DEGRADED,
    SYSTEM_FAILED

} system_state_t;

/* ================= SYSTEM INITIALIZATION ================= */

esp_err_t system_manager_init(void);

esp_err_t system_manager_start(void);

/* ================= SYSTEM STATE MANAGEMENT ================= */

system_state_t system_manager_get_state(void);

bool system_manager_is_operational(void);

void system_manager_update_state(void);

/* ================= SYSTEM INFORMATION ================= */

const char *system_manager_get_state_name(
    system_state_t state
);

/* ================= SYSTEM DIAGNOSTICS ================= */

void system_manager_print_status(void);

#endif
