#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "bsp_i2s.h"
#include "driver/gpio.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    gpio_num_t bclk_io;
    gpio_num_t ws_io;
    gpio_num_t dout_io;
    gpio_num_t din_io;
    gpio_num_t mclk_io;
    int sample_rate_hz;
    int channels;
    int bits_per_sample;
} audio_i2s_config_t;

esp_err_t audio_i2s_init(const audio_i2s_config_t *config,
                             bsp_i2s_bus_t *bus);
esp_err_t audio_i2s_set_enabled(bsp_i2s_bus_t *bus, bool enabled);
esp_err_t audio_i2s_deinit(bsp_i2s_bus_t *bus);

#ifdef __cplusplus
}
#endif
