#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "driver/i2c_master.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    i2c_master_dev_handle_t dev;
    uint16_t device_id;
    bool ready;
} app_shtc3_t;

esp_err_t app_shtc3_init(app_shtc3_t *ctx);
esp_err_t app_shtc3_read(app_shtc3_t *ctx, float *temperature_c, float *humidity_percent);
bool app_shtc3_is_ready(const app_shtc3_t *ctx);

#ifdef __cplusplus
}
#endif
