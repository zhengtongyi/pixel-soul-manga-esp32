#pragma once

#include <stdbool.h>

#include "driver/i2s_std.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    i2s_chan_handle_t tx_handle;
    i2s_chan_handle_t rx_handle;
} bsp_i2s_bus_t;

esp_err_t bsp_i2s_bus_init(void);
bool bsp_i2s_bus_is_ready(void);
esp_err_t bsp_i2s_bus_get(bsp_i2s_bus_t *out);
esp_err_t bsp_i2s_bus_set_enabled(bool enabled);

#ifdef __cplusplus
}
#endif
