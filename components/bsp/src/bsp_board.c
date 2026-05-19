#include "bsp_board.h"

#include "bsp_config.h"
#include "bsp_i2c.h"
#include "bsp_i2s.h"
#include "esp_check.h"

static const char *TAG = "bsp_board";

static const bsp_board_config_t s_board_config = {
    .i2c_port = BSP_I2C_MASTER_PORT,
    .i2c_scl_io = BSP_I2C_MASTER_SCL_GPIO,
    .i2c_sda_io = BSP_I2C_MASTER_SDA_GPIO,
    .i2c_freq_hz = BSP_I2C_MASTER_FREQ_HZ,
    .i2c_timeout_ms = BSP_I2C_TIMEOUT_MS,

    .i2s_bclk_io = BSP_AUDIO_I2S_BCLK_IO,
    .i2s_ws_io = BSP_AUDIO_I2S_WS_IO,
    .i2s_dout_io = BSP_AUDIO_I2S_DOUT_IO,
    .i2s_din_io = BSP_AUDIO_I2S_DIN_IO,
    .i2s_mclk_io = BSP_AUDIO_I2S_MCLK_IO,

    .pa_en_io = BSP_AUDIO_PA_EN_IO,
    .button_key_io = BSP_BUTTON_KEY_GPIO,
    .button_boot_io = BSP_BUTTON_BOOT_GPIO,

    .display_mosi_io = BSP_DISPLAY_MOSI_GPIO,
    .display_sclk_io = BSP_DISPLAY_SCLK_GPIO,
    .display_dc_io = BSP_DISPLAY_DC_GPIO,
    .display_cs_io = BSP_DISPLAY_CS_GPIO,
    .display_rst_io = BSP_DISPLAY_RST_GPIO,

    .audio_sample_rate_hz = BSP_AUDIO_SAMPLE_RATE_HZ,
    .audio_channels = BSP_AUDIO_CHANNELS,
    .audio_bits_per_sample = BSP_AUDIO_BITS_PER_SAMPLE,
};

const bsp_board_config_t *bsp_board_get_config(void)
{
    return &s_board_config;
}

void bsp_board_init_config_defaults(bsp_board_init_config_t *config)
{
    if (config == NULL) {
        return;
    }

    *config = (bsp_board_init_config_t){
        .buses = {
            .i2c = true,
            .i2s = true,
        },
    };
}

esp_err_t bsp_board_init(const bsp_board_init_config_t *config)
{
    bsp_board_init_config_t defaults;

    if (config == NULL) {
        bsp_board_init_config_defaults(&defaults);
        config = &defaults;
    }

    /* BSP 统一初始化共享 bus；Service 只获取 handle 并挂载自己的外设。 */
    if (config->buses.i2c) {
        ESP_RETURN_ON_ERROR(bsp_i2c_bus_init(), TAG, "I2C bus init failed");
    }
    if (config->buses.i2s) {
        ESP_RETURN_ON_ERROR(bsp_i2s_bus_init(), TAG, "I2S bus init failed");
    }

    return ESP_OK;
}
