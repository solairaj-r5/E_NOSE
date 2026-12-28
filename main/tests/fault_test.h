#ifndef FAULT_TEST_H
#define FAULT_TEST_H

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

typedef struct
{
    uint32_t total;
    uint32_t passed;
    uint32_t failed;
    bool completed;
} fault_test_result_t;

esp_err_t fault_test_start(void);

bool fault_test_is_running(void);

esp_err_t fault_test_get_result(
    fault_test_result_t *result
);

#endif
