#pragma once

#include <stddef.h>
#include <stdint.h>

#include "driver/i2c_master.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t app_i2c_bus_init(void);
bool app_i2c_bus_is_ready(void);

i2c_master_bus_handle_t app_i2c_bus_get_handle(void);

esp_err_t app_i2c_bus_add_device(uint8_t device_address,
                                 uint32_t scl_speed_hz,
                                 i2c_master_dev_handle_t *out_dev);

esp_err_t app_i2c_write(i2c_master_dev_handle_t dev,
                        const uint8_t *data,
                        size_t len);

esp_err_t app_i2c_read(i2c_master_dev_handle_t dev,
                       uint8_t *data,
                       size_t len);

esp_err_t app_i2c_write_read(i2c_master_dev_handle_t dev,
                             const uint8_t *write_buf,
                             size_t write_len,
                             uint8_t *read_buf,
                             size_t read_len);

esp_err_t app_i2c_read_reg(i2c_master_dev_handle_t dev,
                           uint8_t reg,
                           uint8_t *data,
                           size_t len);

esp_err_t app_i2c_write_reg(i2c_master_dev_handle_t dev,
                            uint8_t reg,
                            const uint8_t *data,
                            size_t len);

#ifdef __cplusplus
}
#endif
