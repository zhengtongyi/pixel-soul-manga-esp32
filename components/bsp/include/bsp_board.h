#pragma once

#include <stdint.h>

#include "driver/gpio.h"
#include "driver/i2c_master.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    i2c_port_num_t i2c_port;
    gpio_num_t i2c_scl_io;
    gpio_num_t i2c_sda_io;
    uint32_t i2c_freq_hz;
    uint32_t i2c_timeout_ms;

    gpio_num_t i2s_bclk_io;
    gpio_num_t i2s_ws_io;
    gpio_num_t i2s_dout_io;
    gpio_num_t i2s_din_io;
    gpio_num_t i2s_mclk_io;

    gpio_num_t pa_en_io;
    gpio_num_t button_key_io;
    gpio_num_t button_boot_io;

    gpio_num_t display_mosi_io;
    gpio_num_t display_sclk_io;
    gpio_num_t display_dc_io;
    gpio_num_t display_cs_io;
    gpio_num_t display_rst_io;

    uint8_t es8311_addr;
    uint8_t es7210_addr;
    uint8_t shtc3_addr;
    uint8_t pcf85063_addr;

    float shtc3_temp_offset_c;
    int time_valid_min_year;

    int audio_sample_rate_hz;
    int audio_channels;
    int audio_bits_per_sample;
} bsp_board_config_t;

const bsp_board_config_t *bsp_board_get_config(void);

#ifdef __cplusplus
}
#endif
