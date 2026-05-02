#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "audio_i2s.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_codec_dev.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    i2c_port_num_t i2c_port;
    gpio_num_t i2c_scl_io;
    gpio_num_t i2c_sda_io;
    uint32_t i2c_freq_hz;
    gpio_num_t i2s_bclk_io;
    gpio_num_t i2s_ws_io;
    gpio_num_t i2s_dout_io;
    gpio_num_t i2s_din_io;
    gpio_num_t i2s_mclk_io;
    gpio_num_t pa_en_io;
    uint8_t es8311_addr;
    uint8_t es7210_addr;
} audio_board_codec_config_t;

typedef struct {
    int sample_rate_hz;
    int channels;
    int bits_per_sample;
} audio_board_format_config_t;

typedef struct {
    uint8_t mic_selected;
} audio_board_adc_config_t;

typedef struct {
    i2c_master_bus_handle_t i2c_bus;
    audio_i2s_bus_t i2s;
} audio_board_bus_t;

const audio_board_codec_config_t *audio_board_get_codec_config(void);
const audio_board_format_config_t *audio_board_get_format_config(void);

esp_err_t audio_board_pa_init(void);
esp_err_t audio_board_pa_set_enabled(bool enabled);

esp_err_t audio_board_bus_init(audio_board_bus_t *bus);
esp_err_t audio_board_bus_deinit(audio_board_bus_t *bus);
esp_err_t audio_board_bus_probe_codec(audio_board_bus_t *bus,
                                          uint8_t addr,
                                          const char *name);
esp_err_t audio_board_bus_set_enabled(audio_board_bus_t *bus, bool enabled);
void audio_board_i2c_scan(audio_board_bus_t *bus);

esp_err_t audio_board_dac_init(const audio_board_bus_t *bus,
                                   esp_codec_dev_handle_t *out_dev);
esp_err_t audio_board_adc_init(const audio_board_bus_t *bus,
                                   esp_codec_dev_handle_t *out_dev);
esp_err_t audio_board_adc_init_with_config(const audio_board_bus_t *bus,
                                               esp_codec_dev_handle_t *out_dev,
                                               const audio_board_adc_config_t *config);
esp_err_t audio_board_dac_deinit(void);
esp_err_t audio_board_adc_deinit(void);

#ifdef __cplusplus
}
#endif
