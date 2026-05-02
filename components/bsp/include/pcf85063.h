#pragma once

#include <stdbool.h>
#include <time.h>

#include "driver/i2c_master.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    i2c_master_dev_handle_t dev;
    bool present;
} pcf85063_t;

esp_err_t pcf85063_init(pcf85063_t *ctx);
esp_err_t pcf85063_read_time(pcf85063_t *ctx, struct tm *out_tm, bool *out_valid);
esp_err_t pcf85063_write_time(pcf85063_t *ctx, const struct tm *tm_time);
bool pcf85063_is_present(const pcf85063_t *ctx);

#ifdef __cplusplus
}
#endif
