#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "driver/gpio.h"
#include "driver/i2s_std.h"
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

typedef struct {
    i2s_chan_handle_t tx_handle;
    i2s_chan_handle_t rx_handle;
} audio_i2s_bus_t;

esp_err_t audio_i2s_init(const audio_i2s_config_t *config,
                             audio_i2s_bus_t *bus);
esp_err_t audio_i2s_set_enabled(audio_i2s_bus_t *bus, bool enabled);
esp_err_t audio_i2s_deinit(audio_i2s_bus_t *bus);

#ifdef __cplusplus
}
#endif
