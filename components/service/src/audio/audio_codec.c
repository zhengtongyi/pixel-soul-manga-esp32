#include "audio_codec.h"

#include <limits.h>
#include <string.h>

#include "audio_codec_board.h"
#include "esp_codec_dev.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static const char *TAG = "audio_codec";

#define AUDIO_CODEC_DEFAULT_MIC_SELECT  ((uint8_t)0x01)
#define AUDIO_CODEC_DEFAULT_GAIN_DB     24.0f

typedef struct {
    bool shared_inited;
    bool bus_enabled;
    bool dac_active;
    bool adc_active;
    audio_board_bus_t bus;
} audio_codec_hw_t;

static audio_codec_hw_t s_hw;
static SemaphoreHandle_t s_hw_lock;
static StaticSemaphore_t s_hw_lock_buf;
static portMUX_TYPE s_hw_lock_guard = portMUX_INITIALIZER_UNLOCKED;

const char *audio_codec_err_to_str(audio_codec_err_t err)
{
    switch (err) {
    case AUDIO_CODEC_OK:
        return "AUDIO_CODEC_OK";
    case AUDIO_CODEC_ERR_INVALID_ARG:
        return "AUDIO_CODEC_ERR_INVALID_ARG";
    case AUDIO_CODEC_ERR_INVALID_STATE:
        return "AUDIO_CODEC_ERR_INVALID_STATE";
    case AUDIO_CODEC_ERR_NO_MEM:
        return "AUDIO_CODEC_ERR_NO_MEM";
    case AUDIO_CODEC_ERR_TIMEOUT:
        return "AUDIO_CODEC_ERR_TIMEOUT";
    case AUDIO_CODEC_ERR_IO:
        return "AUDIO_CODEC_ERR_IO";
    case AUDIO_CODEC_ERR_NOT_SUPPORTED:
        return "AUDIO_CODEC_ERR_NOT_SUPPORTED";
    default:
        return "AUDIO_CODEC_ERR_UNKNOWN";
    }
}

esp_err_t audio_codec_err_to_esp(audio_codec_err_t err)
{
    switch (err) {
    case AUDIO_CODEC_OK:
        return ESP_OK;
    case AUDIO_CODEC_ERR_INVALID_ARG:
        return ESP_ERR_INVALID_ARG;
    case AUDIO_CODEC_ERR_INVALID_STATE:
        return ESP_ERR_INVALID_STATE;
    case AUDIO_CODEC_ERR_NO_MEM:
        return ESP_ERR_NO_MEM;
    case AUDIO_CODEC_ERR_TIMEOUT:
        return ESP_ERR_TIMEOUT;
    case AUDIO_CODEC_ERR_NOT_SUPPORTED:
        return ESP_ERR_NOT_SUPPORTED;
    case AUDIO_CODEC_ERR_IO:
    default:
        return ESP_FAIL;
    }
}

static audio_codec_err_t audio_codec_err_from_esp_err(esp_err_t ret)
{
    switch (ret) {
    case ESP_OK:
        return AUDIO_CODEC_OK;
    case ESP_ERR_INVALID_ARG:
        return AUDIO_CODEC_ERR_INVALID_ARG;
    case ESP_ERR_INVALID_STATE:
        return AUDIO_CODEC_ERR_INVALID_STATE;
    case ESP_ERR_NO_MEM:
        return AUDIO_CODEC_ERR_NO_MEM;
    case ESP_ERR_TIMEOUT:
        return AUDIO_CODEC_ERR_TIMEOUT;
    case ESP_ERR_NOT_SUPPORTED:
        return AUDIO_CODEC_ERR_NOT_SUPPORTED;
    default:
        return AUDIO_CODEC_ERR_IO;
    }
}

static audio_codec_err_t audio_codec_err_from_codec_ret(int ret)
{
    switch (ret) {
    case ESP_CODEC_DEV_OK:
        return AUDIO_CODEC_OK;
    case ESP_CODEC_DEV_INVALID_ARG:
        return AUDIO_CODEC_ERR_INVALID_ARG;
    case ESP_CODEC_DEV_WRONG_STATE:
        return AUDIO_CODEC_ERR_INVALID_STATE;
    case ESP_CODEC_DEV_NO_MEM:
        return AUDIO_CODEC_ERR_NO_MEM;
    case ESP_CODEC_DEV_NOT_SUPPORT:
        return AUDIO_CODEC_ERR_NOT_SUPPORTED;
    case ESP_CODEC_DEV_READ_FAIL:
    case ESP_CODEC_DEV_WRITE_FAIL:
    case ESP_CODEC_DEV_DRV_ERR:
    default:
        return AUDIO_CODEC_ERR_IO;
    }
}

static audio_codec_err_t audio_codec_hw_lock(void)
{
    taskENTER_CRITICAL(&s_hw_lock_guard);
    if (s_hw_lock == NULL) {
        s_hw_lock = xSemaphoreCreateMutexStatic(&s_hw_lock_buf);
    }
    taskEXIT_CRITICAL(&s_hw_lock_guard);

    if (s_hw_lock == NULL) {
        return AUDIO_CODEC_ERR_NO_MEM;
    }

    if (xSemaphoreTake(s_hw_lock, portMAX_DELAY) != pdTRUE) {
        return AUDIO_CODEC_ERR_IO;
    }

    return AUDIO_CODEC_OK;
}

static void audio_codec_hw_unlock(void)
{
    if (s_hw_lock != NULL) {
        (void)xSemaphoreGive(s_hw_lock);
    }
}

static bool audio_codec_input_config_valid(const audio_codec_input_config_t *config)
{
    return config != NULL &&
           config->sample_rate > 0 &&
           config->channels > 0 &&
           config->channels <= 4 &&
           ((config->channels % 2) == 0 || config->channels == 1) &&
           config->bits_per_sample > 0 &&
           config->frame_samples > 0 &&
           (config->mic_select == 0 || (config->mic_select & ~((uint8_t)0x0f)) == 0);
}

static bool audio_codec_output_config_valid(const audio_codec_output_config_t *config)
{
    return config != NULL &&
           config->sample_rate > 0 &&
           config->channels > 0 &&
           config->bits_per_sample > 0 &&
           config->default_volume >= 0 &&
           config->default_volume <= 100;
}

static esp_codec_dev_sample_info_t audio_codec_make_sample_info(int sample_rate,
                                                                    int channels,
                                                                    int bits_per_sample)
{
    esp_codec_dev_sample_info_t sample_info = {
        .sample_rate = (uint32_t)sample_rate,
        .channel = (uint8_t)channels,
        .bits_per_sample = (uint8_t)bits_per_sample,
        .channel_mask = 0,
        .mclk_multiple = 0,
    };

    return sample_info;
}

static uint8_t audio_codec_input_mic_select(const audio_codec_input_config_t *config)
{
    if (config != NULL && config->mic_select != 0) {
        return config->mic_select;
    }

    return AUDIO_CODEC_DEFAULT_MIC_SELECT;
}

static float audio_codec_input_gain_db(const audio_codec_input_config_t *config)
{
    if (config != NULL && config->mic_gain_db > 0.0f) {
        return config->mic_gain_db;
    }

    return AUDIO_CODEC_DEFAULT_GAIN_DB;
}

static void audio_codec_hw_log(const char *label)
{
    ESP_LOGI(TAG, "%s shared{inited=%d enabled=%d dac=%d adc=%d}",
             label,
             (int)s_hw.shared_inited,
             (int)s_hw.bus_enabled,
             (int)s_hw.dac_active,
             (int)s_hw.adc_active);
}

static audio_codec_err_t audio_codec_hw_enable_bus_locked(void)
{
    if (!s_hw.shared_inited) {
        return AUDIO_CODEC_ERR_INVALID_STATE;
    }

    esp_err_t ret = audio_board_bus_set_enabled(&s_hw.bus, true);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "audio bus enable failed: %s", esp_err_to_name(ret));
        return audio_codec_err_from_esp_err(ret);
    }

    s_hw.bus_enabled = true;
    return AUDIO_CODEC_OK;
}

static audio_codec_err_t audio_codec_hw_shared_init(void)
{
    const audio_board_codec_config_t *codec_config = NULL;
    esp_err_t ret = ESP_OK;

    if (s_hw.shared_inited) {
        audio_codec_hw_log("reuse");
        return AUDIO_CODEC_OK;
    }

    codec_config = audio_board_get_codec_config();
    if (codec_config == NULL) {
        return AUDIO_CODEC_ERR_INVALID_STATE;
    }

    ret = audio_board_pa_init();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "PA init failed: %s", esp_err_to_name(ret));
        return audio_codec_err_from_esp_err(ret);
    }

    ret = audio_board_bus_init(&s_hw.bus);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "audio bus init failed: %s", esp_err_to_name(ret));
        return audio_codec_err_from_esp_err(ret);
    }

    ret = audio_board_bus_probe_codec(&s_hw.bus, codec_config->es8311_addr, "ES8311");
    if (ret != ESP_OK) {
        goto fail;
    }

    ret = audio_board_bus_probe_codec(&s_hw.bus, codec_config->es7210_addr, "ES7210");
    if (ret != ESP_OK) {
        goto fail;
    }

    ret = audio_board_bus_set_enabled(&s_hw.bus, true);
    if (ret != ESP_OK) {
        goto fail;
    }

    s_hw.shared_inited = true;
    s_hw.bus_enabled = true;
    audio_codec_hw_log("init done");
    return AUDIO_CODEC_OK;

fail:
    (void)audio_board_bus_deinit(&s_hw.bus);
    memset(&s_hw, 0, sizeof(s_hw));
    ESP_LOGE(TAG, "shared init failed: %s", esp_err_to_name(ret));
    return audio_codec_err_from_esp_err(ret);
}

audio_codec_err_t audio_codec_hw_init_once(void)
{
    audio_codec_err_t ret = audio_codec_hw_lock();
    if (ret != AUDIO_CODEC_OK) {
        return ret;
    }

    ret = audio_codec_hw_shared_init();
    audio_codec_hw_unlock();
    return ret;
}

audio_codec_err_t audio_codec_hw_deinit_once(void)
{
    audio_codec_err_t ret = audio_codec_hw_lock();
    if (ret != AUDIO_CODEC_OK) {
        return ret;
    }

    if (!s_hw.shared_inited) {
        audio_codec_hw_unlock();
        return AUDIO_CODEC_OK;
    }

    s_hw.dac_active = false;
    s_hw.adc_active = false;

    ret = audio_codec_err_from_esp_err(audio_board_dac_deinit());
    if (ret != AUDIO_CODEC_OK) {
        goto out;
    }

    ret = audio_codec_err_from_esp_err(audio_board_adc_deinit());
    if (ret != AUDIO_CODEC_OK) {
        goto out;
    }

    if (s_hw.bus_enabled) {
        ret = audio_codec_err_from_esp_err(audio_board_bus_set_enabled(&s_hw.bus, false));
        if (ret != AUDIO_CODEC_OK) {
            goto out;
        }
    }

    ret = audio_codec_err_from_esp_err(audio_board_bus_deinit(&s_hw.bus));
    if (ret == AUDIO_CODEC_OK) {
        memset(&s_hw, 0, sizeof(s_hw));
        audio_codec_hw_log("deinit done");
    }

out:
    audio_codec_hw_unlock();
    return ret;
}

bool audio_codec_hw_is_ready(void)
{
    return s_hw.shared_inited;
}

audio_codec_err_t audio_codec_input_open(audio_codec_input_t *input,
                                           const audio_codec_input_config_t *config)
{
    if (input == NULL || !audio_codec_input_config_valid(config)) {
        return AUDIO_CODEC_ERR_INVALID_ARG;
    }

    if (input->opened) {
        return AUDIO_CODEC_OK;
    }

    memset(input, 0, sizeof(*input));
    input->config = *config;
    input->config.mic_select = audio_codec_input_mic_select(config);
    input->config.mic_gain_db = audio_codec_input_gain_db(config);

    audio_codec_err_t ret = audio_codec_hw_lock();
    if (ret != AUDIO_CODEC_OK) {
        return ret;
    }

    ret = audio_codec_hw_shared_init();
    if (ret != AUDIO_CODEC_OK) {
        goto out;
    }

    audio_board_adc_config_t adc_config = {
        .mic_selected = input->config.mic_select,
    };

    ret = audio_codec_err_from_esp_err(audio_board_adc_init_with_config(&s_hw.bus,
                                                                          &input->dev,
                                                                          &adc_config));
    if (ret != AUDIO_CODEC_OK) {
        goto fail;
    }

    input->dev_ready = true;

    ret = audio_codec_hw_enable_bus_locked();
    if (ret != AUDIO_CODEC_OK) {
        goto fail;
    }

    esp_codec_dev_sample_info_t sample_info = audio_codec_make_sample_info(config->sample_rate,
                                                                               config->channels,
                                                                               config->bits_per_sample);
    int codec_ret = esp_codec_dev_open(input->dev, &sample_info);
    ret = audio_codec_err_from_codec_ret(codec_ret);
    if (ret != AUDIO_CODEC_OK) {
        ESP_LOGE(TAG, "ADC open failed codec_ret=%d", codec_ret);
        goto fail;
    }

    codec_ret = esp_codec_dev_set_in_gain(input->dev, input->config.mic_gain_db);
    ret = audio_codec_err_from_codec_ret(codec_ret);
    if (ret != AUDIO_CODEC_OK) {
        ESP_LOGE(TAG, "ADC set gain failed codec_ret=%d", codec_ret);
        goto fail;
    }

    input->opened = true;
    s_hw.adc_active = true;
    ESP_LOGI(TAG, "input open sr=%d ch=%d bits=%d frame=%d mic=0x%x gain=%.1f",
             input->config.sample_rate,
             input->config.channels,
             input->config.bits_per_sample,
             input->config.frame_samples,
             (unsigned int)input->config.mic_select,
             (double)input->config.mic_gain_db);
    goto out;

fail:
    if (input->dev_ready && input->dev != NULL) {
        (void)esp_codec_dev_close(input->dev);
    }
    memset(input, 0, sizeof(*input));

out:
    audio_codec_hw_unlock();
    return ret;
}

audio_codec_err_t audio_codec_input_close(audio_codec_input_t *input)
{
    if (input == NULL) {
        return AUDIO_CODEC_ERR_INVALID_ARG;
    }

    if (!input->opened) {
        return AUDIO_CODEC_OK;
    }

    audio_codec_err_t ret = audio_codec_hw_lock();
    if (ret != AUDIO_CODEC_OK) {
        return ret;
    }

    if (input->dev_ready) {
        int codec_ret = esp_codec_dev_close(input->dev);
        ret = audio_codec_err_from_codec_ret(codec_ret);
        if (ret != AUDIO_CODEC_OK) {
            ESP_LOGE(TAG, "ADC close failed codec_ret=%d", codec_ret);
        }
    }

    s_hw.adc_active = false;
    input->opened = false;
    input->dev_ready = false;
    input->dev = NULL;

    ESP_LOGI(TAG, "input close");
    audio_codec_hw_unlock();
    return ret;
}

int audio_codec_input_read(audio_codec_input_t *input,
                               void *buffer,
                               size_t size,
                               uint32_t timeout_ms)
{
    (void)timeout_ms;

    if (input == NULL || buffer == NULL || size == 0 || size > (size_t)INT_MAX) {
        return AUDIO_CODEC_ERR_INVALID_ARG;
    }

    if (!input->opened || !input->dev_ready) {
        return AUDIO_CODEC_ERR_INVALID_STATE;
    }

    int codec_ret = esp_codec_dev_read(input->dev, buffer, (int)size);
    audio_codec_err_t ret = audio_codec_err_from_codec_ret(codec_ret);
    if (ret != AUDIO_CODEC_OK) {
        ESP_LOGE(TAG, "ADC read failed codec_ret=%d", codec_ret);
        return ret;
    }

    return (int)size;
}

audio_codec_err_t audio_codec_output_open(audio_codec_output_t *output,
                                            const audio_codec_output_config_t *config)
{
    if (output == NULL || !audio_codec_output_config_valid(config)) {
        return AUDIO_CODEC_ERR_INVALID_ARG;
    }

    if (output->opened) {
        return AUDIO_CODEC_OK;
    }

    memset(output, 0, sizeof(*output));
    output->config = *config;
    output->volume = config->default_volume;

    audio_codec_err_t ret = audio_codec_hw_lock();
    if (ret != AUDIO_CODEC_OK) {
        return ret;
    }

    ret = audio_codec_hw_shared_init();
    if (ret != AUDIO_CODEC_OK) {
        goto out;
    }

    ret = audio_codec_err_from_esp_err(audio_board_dac_init(&s_hw.bus, &output->dev));
    if (ret != AUDIO_CODEC_OK) {
        goto fail;
    }

    output->dev_ready = true;

    ret = audio_codec_hw_enable_bus_locked();
    if (ret != AUDIO_CODEC_OK) {
        goto fail;
    }

    esp_codec_dev_sample_info_t sample_info = audio_codec_make_sample_info(config->sample_rate,
                                                                               config->channels,
                                                                               config->bits_per_sample);
    int codec_ret = esp_codec_dev_open(output->dev, &sample_info);
    ret = audio_codec_err_from_codec_ret(codec_ret);
    if (ret != AUDIO_CODEC_OK) {
        ESP_LOGE(TAG, "DAC open failed codec_ret=%d", codec_ret);
        goto fail;
    }

    codec_ret = esp_codec_dev_set_out_vol(output->dev, output->volume);
    ret = audio_codec_err_from_codec_ret(codec_ret);
    if (ret != AUDIO_CODEC_OK) {
        ESP_LOGE(TAG, "DAC set volume failed codec_ret=%d", codec_ret);
        goto fail;
    }

    output->opened = true;
    s_hw.dac_active = true;
    ESP_LOGI(TAG, "output open sr=%d ch=%d bits=%d vol=%d",
             config->sample_rate,
             config->channels,
             config->bits_per_sample,
             config->default_volume);
    goto out;

fail:
    if (output->dev_ready && output->dev != NULL) {
        (void)esp_codec_dev_close(output->dev);
    }
    memset(output, 0, sizeof(*output));

out:
    audio_codec_hw_unlock();
    return ret;
}

audio_codec_err_t audio_codec_output_close(audio_codec_output_t *output)
{
    if (output == NULL) {
        return AUDIO_CODEC_ERR_INVALID_ARG;
    }

    if (!output->opened) {
        return AUDIO_CODEC_OK;
    }

    audio_codec_err_t ret = audio_codec_hw_lock();
    if (ret != AUDIO_CODEC_OK) {
        return ret;
    }

    output->stop_requested = true;

    if (output->dev_ready) {
        int codec_ret = esp_codec_dev_close(output->dev);
        ret = audio_codec_err_from_codec_ret(codec_ret);
        if (ret != AUDIO_CODEC_OK) {
            ESP_LOGE(TAG, "DAC close failed codec_ret=%d", codec_ret);
        }
    }

    s_hw.dac_active = false;
    output->opened = false;
    output->dev_ready = false;
    output->dev = NULL;

    ESP_LOGI(TAG, "output close total_bytes=%u", (unsigned int)output->total_bytes);
    audio_codec_hw_unlock();
    return ret;
}

int audio_codec_output_write(audio_codec_output_t *output,
                                 const void *data,
                                 size_t size,
                                 uint32_t timeout_ms)
{
    (void)timeout_ms;

    if (output == NULL || data == NULL || size == 0 || size > (size_t)INT_MAX) {
        return AUDIO_CODEC_ERR_INVALID_ARG;
    }

    if (!output->opened || !output->dev_ready || output->stop_requested) {
        return AUDIO_CODEC_ERR_INVALID_STATE;
    }

    int codec_ret = esp_codec_dev_write(output->dev, (void *)data, (int)size);
    audio_codec_err_t ret = audio_codec_err_from_codec_ret(codec_ret);
    if (ret != AUDIO_CODEC_OK) {
        ESP_LOGE(TAG, "DAC write failed codec_ret=%d", codec_ret);
        return ret;
    }

    output->total_bytes += size;
    return (int)size;
}

audio_codec_err_t audio_codec_output_set_volume(audio_codec_output_t *output,
                                                  int volume)
{
    if (output == NULL) {
        return AUDIO_CODEC_ERR_INVALID_ARG;
    }

    if (volume < 0) {
        volume = 0;
    }
    if (volume > 100) {
        volume = 100;
    }

    output->volume = volume;

    if (!output->opened || !output->dev_ready) {
        return AUDIO_CODEC_OK;
    }

    int codec_ret = esp_codec_dev_set_out_vol(output->dev, volume);
    audio_codec_err_t ret = audio_codec_err_from_codec_ret(codec_ret);
    if (ret != AUDIO_CODEC_OK) {
        ESP_LOGE(TAG, "DAC set volume failed codec_ret=%d", codec_ret);
        return ret;
    }

    return AUDIO_CODEC_OK;
}
