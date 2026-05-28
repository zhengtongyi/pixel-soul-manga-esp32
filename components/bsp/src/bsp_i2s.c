#include "bsp_i2s.h"

#include "bsp_board.h"
#include "esp_log.h"
#include "driver/i2s_tdm.h"
#include "soc/soc_caps.h"

static const char *TAG = "bsp_i2s";

static bsp_i2s_bus_t s_bus;
static bool s_ready;

/* BSP 只提供共享 I2S 总线；ES7210/ES8311 codec 能力由 AudioService 私有后端持有。 */
static bool bsp_i2s_config_valid(const bsp_board_config_t *config)
{
    return config != NULL &&
           config->audio_sample_rate_hz > 0 &&
           (config->audio_channels == 1 || config->audio_channels == 2) &&
           (config->audio_bits_per_sample == 16 ||
            config->audio_bits_per_sample == 24 ||
            config->audio_bits_per_sample == 32);
}

static i2s_data_bit_width_t bsp_i2s_bit_width(int bits_per_sample)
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

static i2s_slot_mode_t bsp_i2s_slot_mode(int channels)
{
    return channels == 1 ? I2S_SLOT_MODE_MONO : I2S_SLOT_MODE_STEREO;
}

static esp_err_t bsp_i2s_set_channel_enabled(i2s_chan_handle_t handle, bool enabled)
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

static void bsp_i2s_bus_deinit(void)
{
    if (s_bus.tx_handle != NULL || s_bus.rx_handle != NULL) {
        if (s_bus.rx_handle != NULL) {
            (void)bsp_i2s_set_channel_enabled(s_bus.rx_handle, false);
        }
        if (s_bus.tx_handle != NULL) {
            (void)bsp_i2s_set_channel_enabled(s_bus.tx_handle, false);
        }
    }

    if (s_bus.tx_handle != NULL) {
        (void)i2s_del_channel(s_bus.tx_handle);
        s_bus.tx_handle = NULL;
    }

    if (s_bus.rx_handle != NULL) {
        (void)i2s_del_channel(s_bus.rx_handle);
        s_bus.rx_handle = NULL;
    }

    s_ready = false;
}

esp_err_t bsp_i2s_bus_init(void)
{
    if (s_ready) {
        return ESP_OK;
    }

    const bsp_board_config_t *config = bsp_board_get_config();
    if (config == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    if (!bsp_i2s_config_valid(config)) {
        return ESP_ERR_INVALID_ARG;
    }

    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    /*
     * Cloud TTS can arrive in short bursts with gaps between chunks. Let TX underrun
     * emit zeroes instead of stale DMA samples so gaps become silence, not buzz.
     */
    chan_cfg.auto_clear = true;
    esp_err_t ret = i2s_new_channel(&chan_cfg, &s_bus.tx_handle, &s_bus.rx_handle);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "new channel failed: %s", esp_err_to_name(ret));
        return ret;
    }

    i2s_std_config_t std_cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(config->audio_sample_rate_hz),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(
            bsp_i2s_bit_width(config->audio_bits_per_sample),
            bsp_i2s_slot_mode(config->audio_channels)),
        .gpio_cfg = {
            .mclk = config->i2s_mclk_io,
            .bclk = config->i2s_bclk_io,
            .ws = config->i2s_ws_io,
            .dout = config->i2s_dout_io,
            .din = config->i2s_din_io,
            .invert_flags = {
                .mclk_inv = false,
                .bclk_inv = false,
                .ws_inv = false,
            },
        },
    };

    ret = i2s_channel_init_std_mode(s_bus.tx_handle, &std_cfg);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "tx init failed: %s", esp_err_to_name(ret));
        bsp_i2s_bus_deinit();
        return ret;
    }

#if SOC_I2S_SUPPORTS_TDM
    i2s_tdm_config_t tdm_cfg = {
        .clk_cfg = I2S_TDM_CLK_DEFAULT_CONFIG(config->audio_sample_rate_hz),
        .slot_cfg = I2S_TDM_PHILIPS_SLOT_DEFAULT_CONFIG(
            bsp_i2s_bit_width(config->audio_bits_per_sample),
            I2S_SLOT_MODE_STEREO,
            I2S_TDM_SLOT0 | I2S_TDM_SLOT1 | I2S_TDM_SLOT2 | I2S_TDM_SLOT3),
        .gpio_cfg = {
            .mclk = config->i2s_mclk_io,
            .bclk = config->i2s_bclk_io,
            .ws = config->i2s_ws_io,
            .dout = config->i2s_dout_io,
            .din = config->i2s_din_io,
            .invert_flags = {
                .mclk_inv = false,
                .bclk_inv = false,
                .ws_inv = false,
            },
        },
    };
    /* ES7210 RX uses four TDM slots; current board smoke verified M/R/M/N ordering. */
    tdm_cfg.slot_cfg.total_slot = 4;
    tdm_cfg.slot_cfg.left_align = true;

    ret = i2s_channel_init_tdm_mode(s_bus.rx_handle, &tdm_cfg);
#else
    ret = ESP_ERR_NOT_SUPPORTED;
#endif
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "rx init failed: %s", esp_err_to_name(ret));
        bsp_i2s_bus_deinit();
        return ret;
    }

    s_ready = true;
    ESP_LOGI(TAG, "I2S init ok tx=STD rx=TDM4 bclk=%d ws=%d dout=%d din=%d mclk=%d",
             config->i2s_bclk_io,
             config->i2s_ws_io,
             config->i2s_dout_io,
             config->i2s_din_io,
             config->i2s_mclk_io);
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

    esp_err_t ret = ESP_OK;
    if (enabled) {
        ret = bsp_i2s_set_channel_enabled(s_bus.tx_handle, true);
        if (ret != ESP_OK) {
            return ret;
        }

        ret = bsp_i2s_set_channel_enabled(s_bus.rx_handle, true);
        if (ret != ESP_OK) {
            (void)bsp_i2s_set_channel_enabled(s_bus.tx_handle, false);
            return ret;
        }
    } else {
        (void)bsp_i2s_set_channel_enabled(s_bus.rx_handle, false);
        (void)bsp_i2s_set_channel_enabled(s_bus.tx_handle, false);
    }

    return ESP_OK;
}
