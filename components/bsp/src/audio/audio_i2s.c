#include "audio_i2s.h"

#include "esp_log.h"

static const char *TAG = "audio_i2s";

static bool audio_i2s_config_valid(const audio_i2s_config_t *config)
{
    return config != NULL &&
           config->sample_rate_hz > 0 &&
           (config->channels == 1 || config->channels == 2) &&
           (config->bits_per_sample == 16 ||
            config->bits_per_sample == 24 ||
            config->bits_per_sample == 32);
}

static i2s_data_bit_width_t audio_i2s_bit_width(int bits_per_sample)
{
    switch (bits_per_sample) {
    case 16:
        return I2S_DATA_BIT_WIDTH_16BIT;
    case 24:
        return I2S_DATA_BIT_WIDTH_24BIT;
    case 32:
        return I2S_DATA_BIT_WIDTH_32BIT;
    default:
        return I2S_DATA_BIT_WIDTH_16BIT;
    }
}

static i2s_slot_mode_t audio_i2s_slot_mode(int channels)
{
    return channels == 1 ? I2S_SLOT_MODE_MONO : I2S_SLOT_MODE_STEREO;
}

static esp_err_t audio_i2s_set_channel_enabled(i2s_chan_handle_t handle,
                                                   bool enabled)
{
    i2s_chan_info_t info = {0};

    if (handle == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    esp_err_t ret = i2s_channel_get_info(handle, &info);
    if (ret == ESP_OK && info.is_enabled == enabled) {
        return ESP_OK;
    }

    return enabled ? i2s_channel_enable(handle) : i2s_channel_disable(handle);
}

esp_err_t audio_i2s_init(const audio_i2s_config_t *config,
                             audio_i2s_bus_t *bus)
{
    if (!audio_i2s_config_valid(config) || bus == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    *bus = (audio_i2s_bus_t){0};

    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    esp_err_t ret = i2s_new_channel(&chan_cfg, &bus->tx_handle, &bus->rx_handle);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "new channel failed: %s", esp_err_to_name(ret));
        return ret;
    }

    i2s_std_config_t std_cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(config->sample_rate_hz),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(
            audio_i2s_bit_width(config->bits_per_sample),
            audio_i2s_slot_mode(config->channels)),
        .gpio_cfg = {
            .mclk = config->mclk_io,
            .bclk = config->bclk_io,
            .ws = config->ws_io,
            .dout = config->dout_io,
            .din = config->din_io,
            .invert_flags = {
                .mclk_inv = false,
                .bclk_inv = false,
                .ws_inv = false,
            },
        },
    };

    ret = i2s_channel_init_std_mode(bus->tx_handle, &std_cfg);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "tx init failed: %s", esp_err_to_name(ret));
        (void)audio_i2s_deinit(bus);
        return ret;
    }

    ret = i2s_channel_init_std_mode(bus->rx_handle, &std_cfg);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "rx init failed: %s", esp_err_to_name(ret));
        (void)audio_i2s_deinit(bus);
        return ret;
    }

    ESP_LOGI(TAG, "I2S init ok bclk=%d ws=%d dout=%d din=%d mclk=%d",
             config->bclk_io,
             config->ws_io,
             config->dout_io,
             config->din_io,
             config->mclk_io);

    return ESP_OK;
}

esp_err_t audio_i2s_set_enabled(audio_i2s_bus_t *bus, bool enabled)
{
    if (bus == NULL || bus->tx_handle == NULL || bus->rx_handle == NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    esp_err_t ret = ESP_OK;
    if (enabled) {
        ret = audio_i2s_set_channel_enabled(bus->tx_handle, true);
        if (ret != ESP_OK) {
            return ret;
        }

        ret = audio_i2s_set_channel_enabled(bus->rx_handle, true);
        if (ret != ESP_OK) {
            (void)audio_i2s_set_channel_enabled(bus->tx_handle, false);
            return ret;
        }
    } else {
        (void)audio_i2s_set_channel_enabled(bus->rx_handle, false);
        (void)audio_i2s_set_channel_enabled(bus->tx_handle, false);
    }

    return ESP_OK;
}

esp_err_t audio_i2s_deinit(audio_i2s_bus_t *bus)
{
    if (bus == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    if (bus->tx_handle != NULL || bus->rx_handle != NULL) {
        (void)audio_i2s_set_enabled(bus, false);
    }

    if (bus->tx_handle != NULL) {
        (void)i2s_del_channel(bus->tx_handle);
        bus->tx_handle = NULL;
    }

    if (bus->rx_handle != NULL) {
        (void)i2s_del_channel(bus->rx_handle);
        bus->rx_handle = NULL;
    }

    return ESP_OK;
}
