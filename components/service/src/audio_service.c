#include "audio_service.h"

#include <limits.h>
#include <string.h>

#include "audio/audio_codec.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static const char *TAG = "audio_service";

typedef enum {
    AUDIO_LINK_CLOSED = 0,
    AUDIO_LINK_OPENED,
    AUDIO_LINK_ERROR,
} audio_link_state_t;

typedef struct {
    audio_snapshot_t snapshot;
    audio_codec_input_t input;
    audio_codec_output_t output;
    audio_link_state_t input_state;
    audio_link_state_t output_state;
    uint32_t sample_rate_hz;
    uint8_t channel_count;
    uint8_t bits_per_sample;
    bool initialized;
} audio_service_ctx_t;

static audio_service_ctx_t s_audio;

/* s_lock 只保护状态和 snapshot；阻塞式 codec I/O 不能持有它。 */
static SemaphoreHandle_t s_lock;
/* 方向 I/O 锁用于串行化 read/write 与 close/reset，避免底层 codec 句柄并发关闭。 */
static SemaphoreHandle_t s_input_io_lock;
static SemaphoreHandle_t s_output_io_lock;

static void audio_lock(void)
{
    if (s_lock != NULL) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
    }
}

static void input_io_lock(void)
{
    if (s_input_io_lock != NULL) {
        xSemaphoreTake(s_input_io_lock, portMAX_DELAY);
    }
}

static void input_io_unlock(void)
{
    if (s_input_io_lock != NULL) {
        xSemaphoreGive(s_input_io_lock);
    }
}

static void output_io_lock(void)
{
    if (s_output_io_lock != NULL) {
        xSemaphoreTake(s_output_io_lock, portMAX_DELAY);
    }
}

static void output_io_unlock(void)
{
    if (s_output_io_lock != NULL) {
        xSemaphoreGive(s_output_io_lock);
    }
}

static void audio_unlock(void)
{
    if (s_lock != NULL) {
        xSemaphoreGive(s_lock);
    }
}

static uint32_t resolve_sample_rate(uint32_t value)
{
    return value == 0 ? AUDIO_SERVICE_DEFAULT_SAMPLE_RATE_HZ : value;
}

static uint8_t resolve_channel_count(uint8_t value)
{
    return value == 0 ? AUDIO_SERVICE_DEFAULT_CHANNEL_COUNT : value;
}

static uint8_t resolve_bits_per_sample(uint8_t value)
{
    return value == 0 ? AUDIO_SERVICE_DEFAULT_BITS_PER_SAMPLE : value;
}

static uint16_t resolve_frame_samples(uint16_t value)
{
    return value == 0 ? AUDIO_SERVICE_DEFAULT_FRAME_SAMPLES : value;
}

static int resolve_volume(int value)
{
    if (value < 0) {
        return AUDIO_SERVICE_DEFAULT_VOLUME;
    }
    if (value > 100) {
        return 100;
    }
    return value;
}

static float resolve_mic_gain(float value)
{
    return value <= 0.0f ? AUDIO_SERVICE_DEFAULT_MIC_GAIN_DB : value;
}

static uint32_t isqrt_u64(uint64_t value)
{
    uint64_t result = 0;
    uint64_t bit = 1ULL << 62;

    while (bit > value) {
        bit >>= 2;
    }

    while (bit != 0) {
        if (value >= result + bit) {
            value -= result + bit;
            result = (result >> 1) + bit;
        } else {
            result >>= 1;
        }
        bit >>= 2;
    }

    return (uint32_t)result;
}

static audio_state_t state_from_links_locked(void)
{
    if (s_audio.input_state == AUDIO_LINK_ERROR ||
        s_audio.output_state == AUDIO_LINK_ERROR) {
        return AUDIO_STATE_ERROR;
    }

    bool input_open = s_audio.input_state == AUDIO_LINK_OPENED;
    bool output_open = s_audio.output_state == AUDIO_LINK_OPENED;

    if (input_open && output_open) {
        return AUDIO_STATE_FULL_DUPLEX;
    }
    if (input_open) {
        return AUDIO_STATE_INPUT;
    }
    if (output_open) {
        return AUDIO_STATE_OUTPUT;
    }
    return AUDIO_STATE_IDLE;
}

static void update_snapshot_locked(audio_event_t event, esp_err_t err)
{
    s_audio.snapshot.state = state_from_links_locked();
    s_audio.snapshot.last_event = event;
    s_audio.snapshot.last_error = err;
    s_audio.snapshot.input_owner = s_audio.input_state == AUDIO_LINK_OPENED ?
        s_audio.snapshot.input_owner : AUDIO_INPUT_OWNER_NONE;
    s_audio.snapshot.output_owner = s_audio.output_state == AUDIO_LINK_OPENED ?
        s_audio.snapshot.output_owner : AUDIO_OUTPUT_OWNER_NONE;
}

static bool input_config_valid(const audio_input_config_t *config)
{
    return config != NULL &&
           config->owner != AUDIO_INPUT_OWNER_NONE &&
           config->channel_count <= 2 &&
           config->bits_per_sample <= 32;
}

static bool output_config_valid(const audio_output_config_t *config)
{
    return config != NULL &&
           config->owner != AUDIO_OUTPUT_OWNER_NONE &&
           config->channel_count <= 2 &&
           config->bits_per_sample <= 32;
}

static bool format_matches(uint32_t sample_rate_hz,
                           uint8_t channel_count,
                           uint8_t bits_per_sample)
{
    return s_audio.sample_rate_hz == sample_rate_hz &&
           s_audio.channel_count == channel_count &&
           s_audio.bits_per_sample == bits_per_sample;
}

static void make_input_codec_config(const audio_input_config_t *config,
                                    audio_codec_input_config_t *out)
{
    *out = (audio_codec_input_config_t){
        .sample_rate = (int)resolve_sample_rate(config->sample_rate_hz),
        .channels = (int)resolve_channel_count(config->channel_count),
        .bits_per_sample = (int)resolve_bits_per_sample(config->bits_per_sample),
        .frame_samples = (int)resolve_frame_samples(config->frame_samples),
        .mic_select = config->mic_select == 0 ? AUDIO_SERVICE_DEFAULT_MIC_SELECT : config->mic_select,
        .mic_gain_db = resolve_mic_gain(config->mic_gain_db),
    };
}

static void make_output_codec_config(const audio_output_config_t *config,
                                     audio_codec_output_config_t *out)
{
    *out = (audio_codec_output_config_t){
        .sample_rate = (int)resolve_sample_rate(config->sample_rate_hz),
        .channels = (int)resolve_channel_count(config->channel_count),
        .bits_per_sample = (int)resolve_bits_per_sample(config->bits_per_sample),
        .default_volume = resolve_volume(config->volume),
    };
}

static void close_input_locked(void)
{
    (void)audio_codec_input_close(&s_audio.input);
    s_audio.input_state = AUDIO_LINK_CLOSED;
    s_audio.snapshot.input_owner = AUDIO_INPUT_OWNER_NONE;
}

static void close_output_locked(void)
{
    (void)audio_codec_output_close(&s_audio.output);
    s_audio.output_state = AUDIO_LINK_CLOSED;
    s_audio.snapshot.output_owner = AUDIO_OUTPUT_OWNER_NONE;
}

static void account_input_locked(const void *buffer, size_t bytes)
{
    if (bytes == 0) {
        return;
    }

    s_audio.snapshot.input_bytes += bytes;

    if (buffer == NULL || s_audio.bits_per_sample != 16) {
        s_audio.snapshot.input_rms = 0;
        s_audio.snapshot.input_peak = 0;
        return;
    }

    const int16_t *samples = (const int16_t *)buffer;
    size_t sample_count = bytes / sizeof(int16_t);
    uint64_t sum_squares = 0;
    int32_t peak_abs = 0;

    for (size_t i = 0; i < sample_count; ++i) {
        int32_t sample = samples[i];
        int32_t sample_abs = sample < 0 ? -sample : sample;

        if (sample_abs > INT16_MAX) {
            sample_abs = INT16_MAX;
        }
        if (sample_abs > peak_abs) {
            peak_abs = sample_abs;
        }
        sum_squares += (uint64_t)((int64_t)sample * (int64_t)sample);
    }

    s_audio.snapshot.input_rms = sample_count == 0 ? 0 : isqrt_u64(sum_squares / sample_count);
    s_audio.snapshot.input_peak = (int16_t)peak_abs;
}

static void account_output_locked(size_t bytes)
{
    if (bytes == 0) {
        return;
    }

    s_audio.snapshot.output_bytes += bytes;
}

esp_err_t audio_service_init(void)
{
    if (s_audio.initialized) {
        return ESP_OK;
    }

    if (s_lock == NULL) {
        s_lock = xSemaphoreCreateMutex();
    }
    if (s_lock == NULL) {
        return ESP_ERR_NO_MEM;
    }
    if (s_input_io_lock == NULL) {
        s_input_io_lock = xSemaphoreCreateMutex();
    }
    if (s_output_io_lock == NULL) {
        s_output_io_lock = xSemaphoreCreateMutex();
    }
    if (s_input_io_lock == NULL || s_output_io_lock == NULL) {
        return ESP_ERR_NO_MEM;
    }

    memset(&s_audio, 0, sizeof(s_audio));
    s_audio.input_state = AUDIO_LINK_CLOSED;
    s_audio.output_state = AUDIO_LINK_CLOSED;
    s_audio.sample_rate_hz = AUDIO_SERVICE_DEFAULT_SAMPLE_RATE_HZ;
    s_audio.channel_count = AUDIO_SERVICE_DEFAULT_CHANNEL_COUNT;
    s_audio.bits_per_sample = AUDIO_SERVICE_DEFAULT_BITS_PER_SAMPLE;
    s_audio.snapshot.state = AUDIO_STATE_IDLE;
    s_audio.snapshot.last_event = AUDIO_EVENT_NONE;
    s_audio.snapshot.volume = AUDIO_SERVICE_DEFAULT_VOLUME;
    s_audio.initialized = true;

    ESP_LOGI(TAG, "audio service init ok");
    return ESP_OK;
}

esp_err_t audio_service_reset(void)
{
    if (!s_audio.initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    input_io_lock();
    output_io_lock();
    audio_lock();
    close_input_locked();
    close_output_locked();

    s_audio.snapshot.state = AUDIO_STATE_IDLE;
    s_audio.snapshot.last_event = AUDIO_EVENT_NONE;
    s_audio.snapshot.last_error = ESP_OK;
    s_audio.sample_rate_hz = AUDIO_SERVICE_DEFAULT_SAMPLE_RATE_HZ;
    s_audio.channel_count = AUDIO_SERVICE_DEFAULT_CHANNEL_COUNT;
    s_audio.bits_per_sample = AUDIO_SERVICE_DEFAULT_BITS_PER_SAMPLE;
    s_audio.snapshot.input_bytes = 0;
    s_audio.snapshot.output_bytes = 0;
    s_audio.snapshot.input_rms = 0;
    s_audio.snapshot.input_peak = 0;
    s_audio.snapshot.volume = AUDIO_SERVICE_DEFAULT_VOLUME;
    audio_unlock();
    output_io_unlock();
    input_io_unlock();

    return ESP_OK;
}

void audio_service_get_snapshot(audio_snapshot_t *out)
{
    if (out == NULL) {
        return;
    }

    audio_lock();
    *out = s_audio.snapshot;
    audio_unlock();
}

bool audio_service_is_input_active(void)
{
    audio_lock();
    bool active = s_audio.input_state == AUDIO_LINK_OPENED;
    audio_unlock();
    return active;
}

bool audio_service_is_output_active(void)
{
    audio_lock();
    bool active = s_audio.output_state == AUDIO_LINK_OPENED;
    audio_unlock();
    return active;
}

bool audio_service_is_full_duplex(void)
{
    audio_lock();
    bool active = s_audio.input_state == AUDIO_LINK_OPENED &&
                  s_audio.output_state == AUDIO_LINK_OPENED;
    audio_unlock();
    return active;
}

bool audio_service_is_busy(void)
{
    return audio_service_is_input_active() || audio_service_is_output_active();
}

esp_err_t audio_service_start_input(const audio_input_config_t *config)
{
    uint32_t log_sample_rate;
    uint8_t log_channels;
    uint8_t log_bits;

    if (!s_audio.initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    if (!input_config_valid(config)) {
        return ESP_ERR_INVALID_ARG;
    }

    audio_codec_input_config_t codec_config;
    make_input_codec_config(config, &codec_config);

    input_io_lock();
    audio_lock();

    if (s_audio.input_state == AUDIO_LINK_ERROR) {
        update_snapshot_locked(AUDIO_EVENT_INPUT_FAILED, ESP_ERR_INVALID_STATE);
        audio_unlock();
        input_io_unlock();
        return ESP_ERR_INVALID_STATE;
    }

    if (s_audio.input_state == AUDIO_LINK_OPENED) {
        esp_err_t ret = s_audio.snapshot.input_owner == config->owner ?
            ESP_OK : ESP_ERR_INVALID_STATE;
        if (ret != ESP_OK) {
            update_snapshot_locked(AUDIO_EVENT_INPUT_FAILED, ret);
        }
        audio_unlock();
        input_io_unlock();
        return ret;
    }

    if (s_audio.output_state == AUDIO_LINK_OPENED &&
        !format_matches((uint32_t)codec_config.sample_rate,
                        (uint8_t)codec_config.channels,
                        (uint8_t)codec_config.bits_per_sample)) {
        update_snapshot_locked(AUDIO_EVENT_INPUT_FAILED, ESP_ERR_INVALID_ARG);
        audio_unlock();
        input_io_unlock();
        return ESP_ERR_INVALID_ARG;
    }

    audio_codec_err_t audio_ret = audio_codec_input_open(&s_audio.input, &codec_config);
    if (audio_ret != AUDIO_CODEC_OK) {
        esp_err_t ret = audio_codec_err_to_esp(audio_ret);
        s_audio.input_state = AUDIO_LINK_ERROR;
        update_snapshot_locked(AUDIO_EVENT_INPUT_FAILED, ret);
        audio_unlock();
        input_io_unlock();
        return ret;
    }

    s_audio.input_state = AUDIO_LINK_OPENED;
    s_audio.snapshot.input_owner = config->owner;
    s_audio.sample_rate_hz = (uint32_t)codec_config.sample_rate;
    s_audio.channel_count = (uint8_t)codec_config.channels;
    s_audio.bits_per_sample = (uint8_t)codec_config.bits_per_sample;
    s_audio.snapshot.input_bytes = 0;
    s_audio.snapshot.input_rms = 0;
    s_audio.snapshot.input_peak = 0;
    update_snapshot_locked(AUDIO_EVENT_INPUT_STARTED, ESP_OK);
    log_sample_rate = s_audio.sample_rate_hz;
    log_channels = s_audio.channel_count;
    log_bits = s_audio.bits_per_sample;
    audio_unlock();
    input_io_unlock();

    ESP_LOGI(TAG,
             "input started owner=%d sr=%lu ch=%u bits=%u",
             (int)config->owner,
             (unsigned long)log_sample_rate,
             log_channels,
             log_bits);
    return ESP_OK;
}

int audio_service_read_input(void *buffer, size_t size, uint32_t timeout_ms)
{
    if (!s_audio.initialized) {
        return AUDIO_CODEC_ERR_INVALID_STATE;
    }
    if (buffer == NULL || size == 0) {
        return AUDIO_CODEC_ERR_INVALID_ARG;
    }

    input_io_lock();
    audio_lock();
    if (s_audio.input_state != AUDIO_LINK_OPENED) {
        audio_unlock();
        input_io_unlock();
        return AUDIO_CODEC_ERR_INVALID_STATE;
    }
    audio_unlock();

    int read_ret = audio_codec_input_read(&s_audio.input, buffer, size, timeout_ms);
    audio_lock();
    if (read_ret < 0) {
        esp_err_t ret = audio_codec_err_to_esp((audio_codec_err_t)read_ret);
        (void)audio_codec_input_close(&s_audio.input);
        s_audio.input_state = AUDIO_LINK_ERROR;
        s_audio.snapshot.input_owner = AUDIO_INPUT_OWNER_NONE;
        update_snapshot_locked(AUDIO_EVENT_INPUT_FAILED, ret);
        audio_unlock();
        input_io_unlock();
        return read_ret;
    }

    account_input_locked(buffer, (size_t)read_ret);
    audio_unlock();
    input_io_unlock();
    return read_ret;
}

esp_err_t audio_service_stop_input(audio_input_owner_t owner)
{
    size_t log_bytes;

    if (!s_audio.initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    if (owner == AUDIO_INPUT_OWNER_NONE) {
        return ESP_ERR_INVALID_ARG;
    }

    input_io_lock();
    audio_lock();
    if (s_audio.input_state != AUDIO_LINK_OPENED) {
        audio_unlock();
        input_io_unlock();
        return ESP_OK;
    }
    if (s_audio.snapshot.input_owner != owner) {
        update_snapshot_locked(AUDIO_EVENT_INPUT_FAILED, ESP_ERR_INVALID_STATE);
        audio_unlock();
        input_io_unlock();
        return ESP_ERR_INVALID_STATE;
    }

    audio_codec_err_t audio_ret = audio_codec_input_close(&s_audio.input);
    if (audio_ret != AUDIO_CODEC_OK) {
        esp_err_t ret = audio_codec_err_to_esp(audio_ret);
        s_audio.input_state = AUDIO_LINK_ERROR;
        s_audio.snapshot.input_owner = AUDIO_INPUT_OWNER_NONE;
        update_snapshot_locked(AUDIO_EVENT_INPUT_FAILED, ret);
        audio_unlock();
        input_io_unlock();
        return ret;
    }

    s_audio.input_state = AUDIO_LINK_CLOSED;
    s_audio.snapshot.input_owner = AUDIO_INPUT_OWNER_NONE;
    update_snapshot_locked(AUDIO_EVENT_INPUT_STOPPED, ESP_OK);
    log_bytes = s_audio.snapshot.input_bytes;
    audio_unlock();
    input_io_unlock();

    ESP_LOGI(TAG, "input stopped owner=%d bytes=%u",
             (int)owner,
             (unsigned)log_bytes);
    return ESP_OK;
}

esp_err_t audio_service_start_output(const audio_output_config_t *config)
{
    uint32_t log_sample_rate;
    uint8_t log_channels;
    uint8_t log_bits;
    int log_volume;

    if (!s_audio.initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    if (!output_config_valid(config)) {
        return ESP_ERR_INVALID_ARG;
    }

    audio_codec_output_config_t codec_config;
    make_output_codec_config(config, &codec_config);

    output_io_lock();
    audio_lock();

    if (s_audio.output_state == AUDIO_LINK_ERROR) {
        update_snapshot_locked(AUDIO_EVENT_OUTPUT_FAILED, ESP_ERR_INVALID_STATE);
        audio_unlock();
        output_io_unlock();
        return ESP_ERR_INVALID_STATE;
    }

    if (s_audio.output_state == AUDIO_LINK_OPENED) {
        esp_err_t ret = s_audio.snapshot.output_owner == config->owner ?
            ESP_OK : ESP_ERR_INVALID_STATE;
        if (ret != ESP_OK) {
            update_snapshot_locked(AUDIO_EVENT_OUTPUT_FAILED, ret);
        }
        audio_unlock();
        output_io_unlock();
        return ret;
    }

    if (s_audio.input_state == AUDIO_LINK_OPENED &&
        !format_matches((uint32_t)codec_config.sample_rate,
                        (uint8_t)codec_config.channels,
                        (uint8_t)codec_config.bits_per_sample)) {
        update_snapshot_locked(AUDIO_EVENT_OUTPUT_FAILED, ESP_ERR_INVALID_ARG);
        audio_unlock();
        output_io_unlock();
        return ESP_ERR_INVALID_ARG;
    }

    audio_codec_err_t audio_ret = audio_codec_output_open(&s_audio.output, &codec_config);
    if (audio_ret != AUDIO_CODEC_OK) {
        esp_err_t ret = audio_codec_err_to_esp(audio_ret);
        s_audio.output_state = AUDIO_LINK_ERROR;
        update_snapshot_locked(AUDIO_EVENT_OUTPUT_FAILED, ret);
        audio_unlock();
        output_io_unlock();
        return ret;
    }

    s_audio.output_state = AUDIO_LINK_OPENED;
    s_audio.snapshot.output_owner = config->owner;
    s_audio.sample_rate_hz = (uint32_t)codec_config.sample_rate;
    s_audio.channel_count = (uint8_t)codec_config.channels;
    s_audio.bits_per_sample = (uint8_t)codec_config.bits_per_sample;
    s_audio.snapshot.output_bytes = 0;
    s_audio.snapshot.volume = codec_config.default_volume;
    update_snapshot_locked(AUDIO_EVENT_OUTPUT_STARTED, ESP_OK);
    log_sample_rate = s_audio.sample_rate_hz;
    log_channels = s_audio.channel_count;
    log_bits = s_audio.bits_per_sample;
    log_volume = s_audio.snapshot.volume;
    audio_unlock();
    output_io_unlock();

    ESP_LOGI(TAG,
             "output started owner=%d sr=%lu ch=%u bits=%u vol=%d",
             (int)config->owner,
             (unsigned long)log_sample_rate,
             log_channels,
             log_bits,
             log_volume);
    return ESP_OK;
}

int audio_service_write_output(const void *data, size_t size, uint32_t timeout_ms)
{
    if (!s_audio.initialized) {
        return AUDIO_CODEC_ERR_INVALID_STATE;
    }
    if (data == NULL || size == 0) {
        return AUDIO_CODEC_ERR_INVALID_ARG;
    }

    output_io_lock();
    audio_lock();
    if (s_audio.output_state != AUDIO_LINK_OPENED) {
        audio_unlock();
        output_io_unlock();
        return AUDIO_CODEC_ERR_INVALID_STATE;
    }
    audio_unlock();

    int write_ret = audio_codec_output_write(&s_audio.output, data, size, timeout_ms);
    audio_lock();
    if (write_ret < 0) {
        esp_err_t ret = audio_codec_err_to_esp((audio_codec_err_t)write_ret);
        (void)audio_codec_output_close(&s_audio.output);
        s_audio.output_state = AUDIO_LINK_ERROR;
        s_audio.snapshot.output_owner = AUDIO_OUTPUT_OWNER_NONE;
        update_snapshot_locked(AUDIO_EVENT_OUTPUT_FAILED, ret);
        audio_unlock();
        output_io_unlock();
        return write_ret;
    }

    account_output_locked((size_t)write_ret);
    audio_unlock();
    output_io_unlock();
    return write_ret;
}

esp_err_t audio_service_stop_output(audio_output_owner_t owner)
{
    size_t log_bytes;

    if (!s_audio.initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    if (owner == AUDIO_OUTPUT_OWNER_NONE) {
        return ESP_ERR_INVALID_ARG;
    }

    output_io_lock();
    audio_lock();
    if (s_audio.output_state != AUDIO_LINK_OPENED) {
        audio_unlock();
        output_io_unlock();
        return ESP_OK;
    }
    if (s_audio.snapshot.output_owner != owner) {
        update_snapshot_locked(AUDIO_EVENT_OUTPUT_FAILED, ESP_ERR_INVALID_STATE);
        audio_unlock();
        output_io_unlock();
        return ESP_ERR_INVALID_STATE;
    }

    audio_codec_err_t audio_ret = audio_codec_output_close(&s_audio.output);
    if (audio_ret != AUDIO_CODEC_OK) {
        esp_err_t ret = audio_codec_err_to_esp(audio_ret);
        s_audio.output_state = AUDIO_LINK_ERROR;
        s_audio.snapshot.output_owner = AUDIO_OUTPUT_OWNER_NONE;
        update_snapshot_locked(AUDIO_EVENT_OUTPUT_FAILED, ret);
        audio_unlock();
        output_io_unlock();
        return ret;
    }

    s_audio.output_state = AUDIO_LINK_CLOSED;
    s_audio.snapshot.output_owner = AUDIO_OUTPUT_OWNER_NONE;
    update_snapshot_locked(AUDIO_EVENT_OUTPUT_STOPPED, ESP_OK);
    log_bytes = s_audio.snapshot.output_bytes;
    audio_unlock();
    output_io_unlock();

    ESP_LOGI(TAG, "output stopped owner=%d bytes=%u",
             (int)owner,
             (unsigned)log_bytes);
    return ESP_OK;
}

esp_err_t audio_service_set_volume(int volume)
{
    if (!s_audio.initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    int resolved = resolve_volume(volume);
    output_io_lock();
    audio_lock();

    if (s_audio.output_state != AUDIO_LINK_OPENED) {
        s_audio.snapshot.volume = resolved;
        audio_unlock();
        output_io_unlock();
        return ESP_OK;
    }

    audio_codec_err_t audio_ret = audio_codec_output_set_volume(&s_audio.output, resolved);
    if (audio_ret == AUDIO_CODEC_OK) {
        s_audio.snapshot.volume = s_audio.output.volume;
    } else {
        s_audio.output_state = AUDIO_LINK_ERROR;
        update_snapshot_locked(AUDIO_EVENT_OUTPUT_FAILED, audio_codec_err_to_esp(audio_ret));
    }

    audio_unlock();
    output_io_unlock();
    return audio_codec_err_to_esp(audio_ret);
}
