#ifndef APP_CONFIG_H
#define APP_CONFIG_H

/* ================= APPLICATION INFORMATION ================= */

#define APP_NAME    "E-NOSE"
#define APP_VERSION "1.0.0"

/* ================= LAYER BOOT KEY (BIOS vs OS LAYER) ================= */
/* 0 = BIOS_ONLY (Hardware & sensor bus self-test without OS tasks)       */
/* 1 = OS_FULL   (Full FreeRTOS multitasking + Health Monitor + LVGL UI)  */
#define ENOSE_BOOT_MODE_BIOS 0
#define ENOSE_BOOT_MODE_OS   1
#define ENOSE_BOOT_MODE_KEY  ENOSE_BOOT_MODE_OS

/* ================= TASK STACK SIZES ================= */

#define UI_TASK_STACK_SIZE      8192
#define BMP280_TASK_STACK_SIZE  4096
#define DHT11_TASK_STACK_SIZE   4096
#define ENS160_TASK_STACK_SIZE  4096
#define ANALOG_TASK_STACK_SIZE  4096
#define HEALTH_TASK_STACK_SIZE  4096

/* ================= TASK PRIORITIES ================= */

#define UI_TASK_PRIORITY      5
#define BMP280_TASK_PRIORITY  4
#define ENS160_TASK_PRIORITY  4
#define DHT11_TASK_PRIORITY   4
#define ANALOG_TASK_PRIORITY  4
#define HEALTH_TASK_PRIORITY  3

/* ================= CPU CORE ALLOCATION ================= */

#define UI_TASK_CORE      1
#define BMP280_TASK_CORE  0
#define ENS160_TASK_CORE  0
#define DHT11_TASK_CORE   0
#define ANALOG_TASK_CORE  0
#define HEALTH_TASK_CORE  0

/* ================= UI CONFIGURATION ================= */

#define UI_UPDATE_INTERVAL_MS 1000
#define UI_TASK_DELAY_MS      10

/* ================= SENSOR SAMPLING CONFIGURATION ================= */

#define BMP280_SAMPLE_INTERVAL_MS 1000
#define BMP280_STALE_TIMEOUT_MS   3000

#define DHT11_SAMPLE_INTERVAL_MS  2000
#define DHT11_STALE_TIMEOUT_MS    6000

#define ENS160_SAMPLE_INTERVAL_MS 1000
#define ENS160_STALE_TIMEOUT_MS   3000

#define ANALOG_SAMPLE_INTERVAL_MS 1000
#define ANALOG_STALE_TIMEOUT_MS   3000

/* MQ Sensor heater warm-up period (ms) */
#define MQ_WARMUP_TIME_MS         30000

/* Soil Moisture default calibration limits (millivolts at 3.3V supply) */
#define SOIL_DRY_MV               2600
#define SOIL_WET_MV               1100

/* ================= COMMUNICATION CONFIGURATION ================= */

#define I2C_TIMEOUT_MS 100

/* ================= ERROR RECOVERY ================= */

#define MAX_CONSECUTIVE_ERRORS 3
#define RECOVERY_INTERVAL_MS   5000

/* ================= HEALTH MONITORING ================= */

#define HEALTH_CHECK_INTERVAL_MS 1000
#define HEARTBEAT_TIMEOUT_MS     10000

/* ================= DATA MANAGEMENT ================= */

#define SENSOR_QUEUE_LENGTH  1
#define DATA_LOCK_TIMEOUT_MS 50

/* ================= FAULT TEST CONFIGURATION ================= */

#define ENABLE_FAULT_TEST          0
#define FAULT_TEST_TASK_STACK_SIZE 4096
#define FAULT_TEST_TASK_PRIORITY   2
#define FAULT_TEST_TASK_CORE       0

#endif

