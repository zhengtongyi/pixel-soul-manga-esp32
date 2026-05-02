#include "audio_board.h"

#include <string.h>

#include "bsp_config.h"
#include "i2c_bus.h"
#include "audio_codec_ctrl_if.h"
#include "audio_codec_data_if.h"
#include "audio_codec_gpio_if.h"
#include "driver/gpio.h"
#include "esp_check.h"
#include "esp_codec_dev_defaults.h"
#include "esp_log.h"
#include "es7210_adc.h"
#include "es8311_codec.h"

static const char *TAG = "audio_board";

#define BSP_AUDIO_I2S_BCLK_IO          GPIO_NUM_9
#define BSP_AUDIO_I2S_WS_IO            GPIO_NUM_45
#define BSP_AUDIO_I2S_DOUT_IO          GPIO_NUM_8
#define BSP_AUDIO_I2S_DIN_IO           GPIO_NUM_10
#define BSP_AUDIO_I2S_MCLK_IO          GPIO_NUM_16
#define BSP_AUDIO_PA_EN_IO             GPIO_NUM_46
#define BSP_AUDIO_ES8311_ADDR          0x18
#define BSP_AUDIO_ES7210_ADDR          0x40
#define BSP_AUDIO_SAMPLE_RATE_HZ       16000
#define BSP_AUDIO_CHANNELS             1
#define BSP_AUDIO_BITS_PER_SAMPLE      16

static const audio_board_codec_config_t s_codec_config = {
    .i2c_port = BSP_I2C_MASTER_PORT,
    .i2c_scl_io = BSP_I2C_MASTER_SCL_GPIO,
    .i2c_sda_io = BSP_I2C_MASTER_SDA_GPIO,
    .i2c_freq_hz = BSP_I2C_MASTER_FREQ_HZ,
    .i2s_bclk_io = BSP_AUDIO_I2S_BCLK_IO,
    .i2s_ws_io = BSP_AUDIO_I2S_WS_IO,
    .i2s_dout_io = BSP_AUDIO_I2S_DOUT_IO,
    .i2s_din_io = BSP_AUDIO_I2S_DIN_IO,
    .i2s_mclk_io = BSP_AUDIO_I2S_MCLK_IO,
    .pa_en_io = BSP_AUDIO_PA_EN_IO,
    .es8311_addr = BSP_AUDIO_ES8311_ADDR,
    .es7210_addr = BSP_AUDIO_ES7210_ADDR,
};

static const audio_board_format_config_t s_format_config = {
    .sample_rate_hz = BSP_AUDIO_SAMPLE_RATE_HZ,
    .channels = BSP_AUDIO_CHANNELS,
    .bits_per_sample = BSP_AUDIO_BITS_PER_SAMPLE,
};

static const audio_codec_data_if_t *s_audio_data_if;
static const audio_codec_gpio_if_t *s_audio_gpio_if;

static const audio_codec_ctrl_if_t *s_dac_ctrl_if;
static const audio_codec_if_t *s_dac_codec_if;
static esp_codec_dev_handle_t s_dac_dev;

static const audio_codec_ctrl_if_t *s_adc_ctrl_if;
static const audio_codec_if_t *s_adc_codec_if;
static esp_codec_dev_handle_t s_adc_dev;
static uint8_t s_adc_mic_selected = ES7210_SEL_MIC1;

const audio_board_codec_config_t *audio_board_get_codec_config(void)
{
    return &s_codec_config;
}

const audio_board_format_config_t *audio_board_get_format_config(void)
{
    return &s_format_config;
}

esp_err_t audio_board_pa_init(void)
{
    if (s_codec_config.pa_en_io == GPIO_NUM_NC) {
        return ESP_OK;
    }

    gpio_config_t io_conf = {
        .pin_bit_mask = (1ULL << s_codec_config.pa_en_io),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = 0,
        .pull_down_en = 0,
        .intr_type = GPIO_INTR_DISABLE,
    };

    ESP_RETURN_ON_ERROR(gpio_config(&io_conf), TAG, "PA gpio config failed");
    ESP_RETURN_ON_ERROR(gpio_set_level(s_codec_config.pa_en_io, 0), TAG, "PA off failed");
    ESP_LOGI(TAG, "PA ready gpio=%d", s_codec_config.pa_en_io);
    return ESP_OK;
}

esp_err_t audio_board_pa_set_enabled(bool enabled)
{
    if (s_codec_config.pa_en_io == GPIO_NUM_NC) {
        return ESP_OK;
    }

    ESP_RETURN_ON_ERROR(gpio_set_level(s_codec_config.pa_en_io, enabled ? 1 : 0),
                        TAG,
                        "set PA failed");
    ESP_LOGI(TAG, "PA level=%d", enabled ? 1 : 0);
    return ESP_OK;
}

esp_err_t audio_board_bus_init(audio_board_bus_t *bus)
{
    if (bus == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    *bus = (audio_board_bus_t){0};

    ESP_RETURN_ON_ERROR(i2c_bus_init(), TAG, "shared I2C init failed");
    ESP_RETURN_ON_FALSE(i2c_bus_is_ready(), ESP_ERR_INVALID_STATE, TAG, "shared I2C not ready");

    bus->i2c_bus = i2c_bus_get_handle();

    audio_i2s_config_t i2s_config = {
        .bclk_io = s_codec_config.i2s_bclk_io,
        .ws_io = s_codec_config.i2s_ws_io,
        .dout_io = s_codec_config.i2s_dout_io,
        .din_io = s_codec_config.i2s_din_io,
        .mclk_io = s_codec_config.i2s_mclk_io,
        .sample_rate_hz = s_format_config.sample_rate_hz,
        .channels = s_format_config.channels,
        .bits_per_sample = s_format_config.bits_per_sample,
    };

    esp_err_t ret = audio_i2s_init(&i2s_config, &bus->i2s);
    if (ret != ESP_OK) {
        bus->i2c_bus = NULL;
        return ret;
    }

    ESP_LOGI(TAG, "audio bus ready i2c_port=%d i2s_bclk=%d ws=%d dout=%d din=%d",
             s_codec_config.i2c_port,
             s_codec_config.i2s_bclk_io,
             s_codec_config.i2s_ws_io,
             s_codec_config.i2s_dout_io,
             s_codec_config.i2s_din_io);
    return ESP_OK;
}

esp_err_t audio_board_bus_deinit(audio_board_bus_t *bus)
{
    if (bus == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    (void)audio_i2s_deinit(&bus->i2s);
    bus->i2c_bus = NULL;
    return ESP_OK;
}

esp_err_t audio_board_bus_probe_codec(audio_board_bus_t *bus,
                                          uint8_t addr,
                                          const char *name)
{
    if (bus == NULL || bus->i2c_bus == NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    esp_err_t ret = i2c_master_probe(bus->i2c_bus, addr, 100);
    if (ret == ESP_OK) {
        ESP_LOGI(TAG, "probe ok %s addr=0x%02x", name == NULL ? "codec" : name, addr);
        return ESP_OK;
    }

    ESP_LOGE(TAG, "probe failed %s addr=0x%02x ret=%s",
             name == NULL ? "codec" : name,
             addr,
             esp_err_to_name(ret));
    return ret;
}

esp_err_t audio_board_bus_set_enabled(audio_board_bus_t *bus, bool enabled)
{
    if (bus == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    return audio_i2s_set_enabled(&bus->i2s, enabled);
}

void audio_board_i2c_scan(audio_board_bus_t *bus)
{
    if (bus == NULL || bus->i2c_bus == NULL) {
        return;
    }

    for (uint8_t addr = 0x08; addr < 0x78; addr++) {
        if (i2c_master_probe(bus->i2c_bus, addr, 20) == ESP_OK) {
            ESP_LOGI(TAG, "found i2c device: 0x%02x", addr);
        }
    }
}

static esp_err_t audio_board_links_init(const audio_board_bus_t *bus)
{
    if (bus == NULL || bus->i2s.tx_handle == NULL || bus->i2s.rx_handle == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    if (s_audio_data_if != NULL && s_audio_gpio_if != NULL) {
        return ESP_OK;
    }

    audio_codec_i2s_cfg_t i2s_config = {
        .tx_handle = bus->i2s.tx_handle,
        .rx_handle = bus->i2s.rx_handle,
    };

    s_audio_data_if = audio_codec_new_i2s_data(&i2s_config);
    if (s_audio_data_if == NULL) {
        ESP_LOGE(TAG, "create data_if failed");
        return ESP_FAIL;
    }

    s_audio_gpio_if = audio_codec_new_gpio();
    if (s_audio_gpio_if == NULL) {
        audio_codec_delete_data_if(s_audio_data_if);
        s_audio_data_if = NULL;
        ESP_LOGE(TAG, "create gpio_if failed");
        return ESP_FAIL;
    }

    return ESP_OK;
}

static void audio_board_links_deinit_if_unused(void)
{
    if (s_dac_dev != NULL || s_adc_dev != NULL) {
        return;
    }

    if (s_audio_gpio_if != NULL) {
        audio_codec_delete_gpio_if(s_audio_gpio_if);
        s_audio_gpio_if = NULL;
    }

    if (s_audio_data_if != NULL) {
        audio_codec_delete_data_if(s_audio_data_if);
        s_audio_data_if = NULL;
    }
}

esp_err_t audio_board_dac_init(const audio_board_bus_t *bus,
                                   esp_codec_dev_handle_t *out_dev)
{
    if (bus == NULL || bus->i2c_bus == NULL || out_dev == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    if (s_dac_dev != NULL) {
        *out_dev = s_dac_dev;
        return ESP_OK;
    }

    ESP_RETURN_ON_ERROR(audio_board_links_init(bus), TAG, "links init failed");

    audio_codec_i2c_cfg_t i2c_config = {
        .addr = (uint8_t)(s_codec_config.es8311_addr << 1),
        .bus_handle = bus->i2c_bus,
    };

    s_dac_ctrl_if = audio_codec_new_i2c_ctrl(&i2c_config);
    if (s_dac_ctrl_if == NULL) {
        ESP_LOGE(TAG, "create DAC ctrl_if failed");
        goto fail;
    }

    es8311_codec_cfg_t es8311_config = {
        .codec_mode = ESP_CODEC_DEV_WORK_MODE_DAC,
        .ctrl_if = s_dac_ctrl_if,
        .gpio_if = s_audio_gpio_if,
        .pa_pin = s_codec_config.pa_en_io,
        .use_mclk = (s_codec_config.i2s_mclk_io != GPIO_NUM_NC),
    };

    s_dac_codec_if = es8311_codec_new(&es8311_config);
    if (s_dac_codec_if == NULL) {
        ESP_LOGE(TAG, "create DAC codec_if failed");
        goto fail;
    }

    esp_codec_dev_cfg_t dev_config = {
        .codec_if = s_dac_codec_if,
        .data_if = s_audio_data_if,
        .dev_type = ESP_CODEC_DEV_TYPE_OUT,
    };

    s_dac_dev = esp_codec_dev_new(&dev_config);
    if (s_dac_dev == NULL) {
        ESP_LOGE(TAG, "create DAC device failed");
        goto fail;
    }

    *out_dev = s_dac_dev;
    ESP_LOGI(TAG, "DAC device ready");
    return ESP_OK;

fail:
    if (s_dac_codec_if != NULL) {
        audio_codec_delete_codec_if(s_dac_codec_if);
        s_dac_codec_if = NULL;
    }
    if (s_dac_ctrl_if != NULL) {
        audio_codec_delete_ctrl_if(s_dac_ctrl_if);
        s_dac_ctrl_if = NULL;
    }
    audio_board_links_deinit_if_unused();
    return ESP_FAIL;
}

static void audio_board_adc_release_device(void)
{
    if (s_adc_dev != NULL) {
        (void)esp_codec_dev_close(s_adc_dev);
        esp_codec_dev_delete(s_adc_dev);
        s_adc_dev = NULL;
    }

    if (s_adc_codec_if != NULL) {
        audio_codec_delete_codec_if(s_adc_codec_if);
        s_adc_codec_if = NULL;
    }

    if (s_adc_ctrl_if != NULL) {
        audio_codec_delete_ctrl_if(s_adc_ctrl_if);
        s_adc_ctrl_if = NULL;
    }
}

esp_err_t audio_board_adc_init(const audio_board_bus_t *bus,
                                   esp_codec_dev_handle_t *out_dev)
{
    return audio_board_adc_init_with_config(bus, out_dev, NULL);
}

esp_err_t audio_board_adc_init_with_config(const audio_board_bus_t *bus,
                                               esp_codec_dev_handle_t *out_dev,
                                               const audio_board_adc_config_t *config)
{
    if (bus == NULL || bus->i2c_bus == NULL || out_dev == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    uint8_t mic_selected = ES7210_SEL_MIC1;
    if (config != NULL && config->mic_selected != 0) {
        mic_selected = config->mic_selected;
    }

    if (s_adc_dev != NULL) {
        if (s_adc_mic_selected == mic_selected) {
            *out_dev = s_adc_dev;
            return ESP_OK;
        }

        audio_board_adc_release_device();
    }

    ESP_RETURN_ON_ERROR(audio_board_links_init(bus), TAG, "links init failed");

    audio_codec_i2c_cfg_t i2c_config = {
        .addr = (uint8_t)(s_codec_config.es7210_addr << 1),
        .bus_handle = bus->i2c_bus,
    };

    s_adc_ctrl_if = audio_codec_new_i2c_ctrl(&i2c_config);
    if (s_adc_ctrl_if == NULL) {
        ESP_LOGE(TAG, "create ADC ctrl_if failed");
        goto fail;
    }

    es7210_codec_cfg_t es7210_config = {
        .ctrl_if = s_adc_ctrl_if,
        .mic_selected = mic_selected,
    };

    s_adc_codec_if = es7210_codec_new(&es7210_config);
    if (s_adc_codec_if == NULL) {
        ESP_LOGE(TAG, "create ADC codec_if failed");
        goto fail;
    }

    esp_codec_dev_cfg_t dev_config = {
        .codec_if = s_adc_codec_if,
        .data_if = s_audio_data_if,
        .dev_type = ESP_CODEC_DEV_TYPE_IN,
    };

    s_adc_dev = esp_codec_dev_new(&dev_config);
    if (s_adc_dev == NULL) {
        ESP_LOGE(TAG, "create ADC device failed");
        goto fail;
    }

    s_adc_mic_selected = mic_selected;
    *out_dev = s_adc_dev;
    ESP_LOGI(TAG, "ADC device ready mic=0x%x", (unsigned int)s_adc_mic_selected);
    return ESP_OK;

fail:
    audio_board_adc_release_device();
    audio_board_links_deinit_if_unused();
    return ESP_FAIL;
}

esp_err_t audio_board_dac_deinit(void)
{
    if (s_dac_dev != NULL) {
        (void)esp_codec_dev_close(s_dac_dev);
        esp_codec_dev_delete(s_dac_dev);
        s_dac_dev = NULL;
    }

    if (s_dac_codec_if != NULL) {
        audio_codec_delete_codec_if(s_dac_codec_if);
        s_dac_codec_if = NULL;
    }

    if (s_dac_ctrl_if != NULL) {
        audio_codec_delete_ctrl_if(s_dac_ctrl_if);
        s_dac_ctrl_if = NULL;
    }

    audio_board_links_deinit_if_unused();
    return ESP_OK;
}

esp_err_t audio_board_adc_deinit(void)
{
    audio_board_adc_release_device();
    s_adc_mic_selected = ES7210_SEL_MIC1;
    audio_board_links_deinit_if_unused();
    return ESP_OK;
}
