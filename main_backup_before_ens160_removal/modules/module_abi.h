#ifndef MODULE_ABI_H
#define MODULE_ABI_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_adc/adc_oneshot.h"
#include "system_types.h"
#include "bios_config.h"
#include "sensor_data.h"

#ifdef __cplusplus
extern "C" {
#endif

#define ENOSE_MODULE_MAGIC          0x454E4F53UL /* "ENOS" */
#define ENOSE_MODULE_ABI_VERSION    1U

/* Hardware requirement bitmask */
#define ENOSE_HW_REQ_I2C            (1U << 0)
#define ENOSE_HW_REQ_SPI            (1U << 1)
#define ENOSE_HW_REQ_ADC1           (1U << 2)
#define ENOSE_HW_REQ_ADC2           (1U << 3)
#define ENOSE_HW_REQ_GPIO           (1U << 4)

/* Controlled Host API VTable exposed by Main Runtime to Dynamic Modules */
typedef struct
{
    uint16_t abi_version;
    uint16_t struct_size;

    /* I2C HAL */
    bool (*i2c_is_initialized)(void);
    esp_err_t (*i2c_probe)(uint8_t address);
    esp_err_t (*i2c_add_device)(uint8_t address, uint32_t clock_speed_hz, i2c_master_dev_handle_t *device);
    esp_err_t (*i2c_remove_device)(i2c_master_dev_handle_t device);
    esp_err_t (*i2c_write)(i2c_master_dev_handle_t device, const uint8_t *data, size_t length);
    esp_err_t (*i2c_read)(i2c_master_dev_handle_t device, uint8_t *data, size_t length);
    esp_err_t (*i2c_write_read)(i2c_master_dev_handle_t device, const uint8_t *wdata, size_t wlen, uint8_t *rdata, size_t rlen);
    esp_err_t (*i2c_write_register)(i2c_master_dev_handle_t device, uint8_t reg, uint8_t value);
    esp_err_t (*i2c_read_register)(i2c_master_dev_handle_t device, uint8_t reg, uint8_t *data, size_t length);

    /* SPI & ADC & GPIO HAL */
    bool (*spi_is_initialized)(void);
    bool (*adc_is_initialized)(void);
    esp_err_t (*adc_configure_channel)(adc_unit_t unit, adc_channel_t channel);
    esp_err_t (*adc_read_averaged)(adc_unit_t unit, adc_channel_t channel, uint8_t samples, uint32_t *out_raw, uint32_t *out_mv);
    esp_err_t (*gpio_configure)(const gpio_config_t *cfg);
    esp_err_t (*gpio_set_level)(gpio_num_t gpio_num, uint32_t level);
    int (*gpio_get_level)(gpio_num_t gpio_num);

    /* Data Manager Publishers */
    esp_err_t (*publish_bmp280)(const bmp280_data_t *data);
    esp_err_t (*publish_dht11)(const dht11_data_t *data);
    esp_err_t (*publish_ens160)(const ens160_data_t *data);
    esp_err_t (*publish_mq135)(const mq_sensor_data_t *data);
    esp_err_t (*publish_mq4)(const mq_sensor_data_t *data);
    esp_err_t (*publish_soil)(const soil_data_t *data);

    /* Health & Error Manager */
    esp_err_t (*health_set_state)(module_id_t module, module_state_t state);
    esp_err_t (*health_heartbeat)(module_id_t module);
    esp_err_t (*health_report_error)(module_id_t module, esp_err_t error);
    esp_err_t (*health_record_recovery)(module_id_t module);
    void (*error_clear)(module_id_t module);

    /* OS / Task / Timing / Memory */
    void (*log_msg)(int level, const char *tag, const char *fmt, ...);
    int64_t (*get_time_ms)(void);
    void (*delay_ms)(uint32_t ms);
    void *(*malloc_mem)(size_t size);
    void (*free_mem)(void *ptr);
    esp_err_t (*create_task_core0)(void (*fn)(void *), const char *name, uint32_t stack, void *arg, uint32_t prio, void **out_handle);
    void (*delete_task)(void *handle);
} enose_host_api_t;

/* Descriptor exported by every dynamic module via enose_module_get_descriptor() */
typedef struct
{
    uint32_t magic;
    uint16_t abi_version;
    uint16_t struct_size;

    char id[20];
    char name[32];
    char version[16];
    char min_app_version[16];

    module_id_t health_id;
    bios_feature_id_t bios_gate_id;
    uint32_t hw_req_mask;

    esp_err_t (*init)(const enose_host_api_t *api, void **out_ctx);
    esp_err_t (*start)(void *ctx);
    esp_err_t (*stop)(void *ctx);
    esp_err_t (*deinit)(void *ctx);
    module_state_t (*get_health)(void *ctx);
} enose_module_desc_t;

typedef const enose_module_desc_t *(*enose_module_entry_fn_t)(void);

#define ENOSE_MODULE_ENTRY_SYMBOL "enose_module_get_descriptor"

#ifdef __cplusplus
}
#endif

#endif /* MODULE_ABI_H */

