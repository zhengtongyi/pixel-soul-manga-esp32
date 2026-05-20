#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_err.h"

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

    int audio_sample_rate_hz;
    int audio_channels;
    int audio_bits_per_sample;
} bsp_board_config_t;

typedef struct {
    bool i2c;
    bool i2s;
} bsp_board_bus_init_t;

typedef struct {
    bsp_board_bus_init_t buses;
} bsp_board_init_config_t;

const bsp_board_config_t *bsp_board_get_config(void);
void bsp_board_init_config_defaults(bsp_board_init_config_t *config);
esp_err_t bsp_board_init(const bsp_board_init_config_t *config);

#ifdef __cplusplus
}
#endif
