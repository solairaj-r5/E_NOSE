#ifndef DATA_MANAGER_H
#define DATA_MANAGER_H

#include "esp_err.h"
#include "sensor_data.h"

esp_err_t data_manager_init(void);

esp_err_t data_manager_set_bmp280(const bmp280_data_t *data);
esp_err_t data_manager_get_bmp280(bmp280_data_t *data);

esp_err_t data_manager_set_dht11(const dht11_data_t *data);
esp_err_t data_manager_get_dht11(dht11_data_t *data);

esp_err_t data_manager_set_ens160(const ens160_data_t *data);
esp_err_t data_manager_get_ens160(ens160_data_t *data);

esp_err_t data_manager_set_mq135(const mq_sensor_data_t *data);
esp_err_t data_manager_get_mq135(mq_sensor_data_t *data);

esp_err_t data_manager_set_mq4(const mq_sensor_data_t *data);
esp_err_t data_manager_get_mq4(mq_sensor_data_t *data);

esp_err_t data_manager_set_soil(const soil_data_t *data);
esp_err_t data_manager_get_soil(soil_data_t *data);

#endif
