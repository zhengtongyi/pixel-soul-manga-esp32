#pragma once

#include <stdbool.h>

#include "audio_i2s.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t bsp_i2s_bus_init(void);
bool bsp_i2s_bus_is_ready(void);
esp_err_t bsp_i2s_bus_get(audio_i2s_bus_t *out);
esp_err_t bsp_i2s_bus_set_enabled(bool enabled);

#ifdef __cplusplus
}
#endif
