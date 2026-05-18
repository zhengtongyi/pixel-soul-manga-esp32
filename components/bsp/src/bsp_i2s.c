#include "bsp_i2s.h"

#include <string.h>

#include "audio/audio_i2s.h"
#include "bsp_board.h"

static bsp_i2s_bus_t s_bus;
static bool s_ready;

esp_err_t bsp_i2s_bus_init(void)
{
    if (s_ready) {
        return ESP_OK;
    }

    const bsp_board_config_t *config = bsp_board_get_config();
    if (config == NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    audio_i2s_config_t i2s_config = {
        .bclk_io = config->i2s_bclk_io,
        .ws_io = config->i2s_ws_io,
        .dout_io = config->i2s_dout_io,
        .din_io = config->i2s_din_io,
        .mclk_io = config->i2s_mclk_io,
        .sample_rate_hz = config->audio_sample_rate_hz,
        .channels = config->audio_channels,
        .bits_per_sample = config->audio_bits_per_sample,
    };

    esp_err_t ret = audio_i2s_init(&i2s_config, &s_bus);
    if (ret != ESP_OK) {
        memset(&s_bus, 0, sizeof(s_bus));
        s_ready = false;
        return ret;
    }

    s_ready = true;
    return ESP_OK;
}

bool bsp_i2s_bus_is_ready(void)
{
    return s_ready && s_bus.tx_handle != NULL && s_bus.rx_handle != NULL;
}

esp_err_t bsp_i2s_bus_get(bsp_i2s_bus_t *out)
{
    if (out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    if (!bsp_i2s_bus_is_ready()) {
        return ESP_ERR_INVALID_STATE;
    }

    *out = s_bus;
    return ESP_OK;
}

esp_err_t bsp_i2s_bus_set_enabled(bool enabled)
{
    if (!bsp_i2s_bus_is_ready()) {
        return ESP_ERR_INVALID_STATE;
    }

    return audio_i2s_set_enabled(&s_bus, enabled);
}
