#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "driver/i2c_master.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    i2c_master_bus_handle_t bus;
    uint8_t device_address;
    uint32_t scl_speed_hz;
    uint32_t timeout_ms;
    float temperature_offset_c;
} shtc3_config_t;

typedef struct {
    i2c_master_dev_handle_t dev;
    uint16_t device_id;
    uint32_t timeout_ms;
    float temperature_offset_c;
    bool ready;
} shtc3_t;

esp_err_t shtc3_init(shtc3_t *ctx, const shtc3_config_t *config);
esp_err_t shtc3_read(shtc3_t *ctx, float *temperature_c, float *humidity_percent);
bool shtc3_is_ready(const shtc3_t *ctx);

#ifdef __cplusplus
}
#endif
