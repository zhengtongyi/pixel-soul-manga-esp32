#pragma once

#include <stdbool.h>

#include "driver/i2c_master.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t bsp_i2c_bus_init(void);
bool bsp_i2c_bus_is_ready(void);
esp_err_t bsp_i2c_bus_get(i2c_master_bus_handle_t *out);

#ifdef __cplusplus
}
#endif
