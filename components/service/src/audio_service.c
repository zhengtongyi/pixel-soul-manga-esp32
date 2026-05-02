#include "audio_service.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "audio_codec.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

static const char *TAG = "audio_service";

#define AUDIO_SERVICE_FILE_CHUNK_BYTES          1024U
#define AUDIO_SERVICE_PLAYBACK_TASK_STACK       4096U
#define AUDIO_SERVICE_PLAYBACK_TASK_PRIORITY    4U

typedef struct {
    audio_snapshot_t snapshot;
    audio_codec_input_t input;
    audio_codec_output_t output;
    audio_link_state_t input_state;
    audio_link_state_t output_state;
    audio_input_stats_t input_stats;
    audio_output_stats_t output_stats;
    FILE *record_file;
    FILE *playback_file;
    TaskHandle_t playback_task;
    uint8_t *record_buffer;
    size_t record_buffer_size;
    bool playback_stop_requested;
    bool initialized;
} audio_service_ctx_t;

static audio_service_ctx_t s_audio;
static SemaphoreHandle_t s_lock;
static audio_service_event_cb_t s_event_cb;
static void *s_event_ctx;

static int64_t audio_now_ms(void)
{
    return esp_timer_get_time() / 1000;
}

static void audio_lock(void)
{
    if (s_lock != NULL) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
    }
}

static void audio_unlock(void)
{
    if (s_lock != NULL) {
        xSemaphoreGive(s_lock);
    }
}

static audio_state_t audio_state_from_links_locked(void)
{
    if (s_audio.input_state == AUDIO_LINK_STATE_ERROR ||
        s_audio.output_state == AUDIO_LINK_STATE_ERROR) {
        return AUDIO_STATE_ERROR;
    }

    bool input_open = s_audio.input_state == AUDIO_LINK_STATE_OPENED;
    bool output_open = s_audio.output_state == AUDIO_LINK_STATE_OPENED;

    if (input_open && output_open) {
        return AUDIO_STATE_FULL_DUPLEX;
    }
    if (input_open) {
        return AUDIO_STATE_RECORDING;
    }
    if (output_open) {
        return AUDIO_STATE_PLAYING;
    }
    return AUDIO_STATE_IDLE;
}

static void audio_update_derived_state_locked(audio_event_t event, esp_err_t error)
{
    s_audio.snapshot.state = error == ESP_OK ? audio_state_from_links_locked() : AUDIO_STATE_ERROR;
    s_audio.snapshot.last_event = event;
    s_audio.snapshot.last_error = error;
    s_audio.snapshot.updated_at_ms = audio_now_ms();
}

static size_t audio_bytes_per_frame(int channels, int bits_per_sample)
{
    if (channels <= 0) {
        channels = AUDIO_SERVICE_DEFAULT_CHANNEL_COUNT;
    }
    if (bits_per_sample <= 0) {
        bits_per_sample = AUDIO_SERVICE_DEFAULT_BITS_PER_SAMPLE;
    }

    size_t bytes_per_sample = (size_t)bits_per_sample / 8U;
    if (bytes_per_sample == 0) {
        bytes_per_sample = 1;
    }

    return (size_t)channels * bytes_per_sample;
}

static uint32_t audio_isqrt_u64(uint64_t value)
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

static void audio_account_input_read_locked(const void *buffer, size_t bytes)
{
    if (bytes == 0) {
        return;
    }

    s_audio.input_stats.bytes += bytes;
    s_audio.input_stats.frames += bytes / audio_bytes_per_frame(s_audio.input.config.channels,
                                                                 s_audio.input.config.bits_per_sample);
    s_audio.snapshot.recorded_bytes += bytes;
    s_audio.snapshot.updated_at_ms = audio_now_ms();

    if (buffer == NULL || s_audio.input.config.bits_per_sample != 16) {
        s_audio.input_stats.rms = 0;
        s_audio.input_stats.peak = 0;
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

    s_audio.input_stats.rms = sample_count == 0 ? 0 : audio_isqrt_u64(sum_squares / sample_count);
    s_audio.input_stats.peak = (int16_t)peak_abs;
}

static void audio_account_output_write_locked(size_t bytes)
{
    if (bytes == 0) {
        return;
    }

    s_audio.output_stats.bytes += bytes;
    s_audio.output_stats.frames += bytes / audio_bytes_per_frame(s_audio.output.config.channels,
                                                                  s_audio.output.config.bits_per_sample);
    s_audio.snapshot.played_bytes += bytes;
    s_audio.snapshot.updated_at_ms = audio_now_ms();
}

static void audio_reset_link_stats_locked(void)
{
    memset(&s_audio.input_stats, 0, sizeof(s_audio.input_stats));
    memset(&s_audio.output_stats, 0, sizeof(s_audio.output_stats));
    s_audio.snapshot.recorded_bytes = 0;
    s_audio.snapshot.played_bytes = 0;
}

static esp_err_t post_audio_service_event(audio_event_t audio_event)
{
    if (s_event_cb != NULL) {
        s_event_cb(audio_event, s_event_ctx);
    }

    return ESP_OK;
}
static uint32_t audio_resolve_sample_rate(uint32_t value)
{
    return value == 0 ? AUDIO_SERVICE_DEFAULT_SAMPLE_RATE_HZ : value;
}

static uint8_t audio_resolve_channel_count(uint8_t value)
{
    return value == 0 ? AUDIO_SERVICE_DEFAULT_CHANNEL_COUNT : value;
}

static uint8_t audio_resolve_bits_per_sample(uint8_t value)
{
    return value == 0 ? AUDIO_SERVICE_DEFAULT_BITS_PER_SAMPLE : value;
}

static uint16_t audio_resolve_frame_samples(uint16_t value)
{
    return value == 0 ? AUDIO_SERVICE_DEFAULT_FRAME_SAMPLES : value;
}

static int audio_resolve_volume(int value)
{
    if (value < 0) {
        return AUDIO_SERVICE_DEFAULT_VOLUME;
    }
    if (value > 100) {
        return 100;
    }
    return value;
}

static void audio_update_state_locked(audio_state_t state,
                                      audio_event_t event,
                                      esp_err_t error)
{
    s_audio.snapshot.state = state;
    s_audio.snapshot.last_event = event;
    s_audio.snapshot.last_error = error;
    s_audio.snapshot.updated_at_ms = audio_now_ms();
}

static bool audio_record_config_valid(const audio_record_config_t *config)
{
    if (config == NULL) {
        return false;
    }

    if (config->channel_count > 2 || config->bits_per_sample > 32) {
        return false;
    }

    switch (config->target) {
    case AUDIO_RECORD_TARGET_MEMORY:
        if ((config->buffer == NULL) != (config->buffer_size == 0)) {
            return false;
        }
        return true;
    case AUDIO_RECORD_TARGET_SD_FILE:
        return config->file_path != NULL && config->file_path[0] != '\0';
    default:
        return false;
    }
}

static void audio_make_record_codec_config(const audio_record_config_t *config,
                                           audio_codec_input_config_t *out)
{
    *out = (audio_codec_input_config_t){
        .sample_rate = (int)audio_resolve_sample_rate(config->sample_rate_hz),
        .channels = (int)audio_resolve_channel_count(config->channel_count),
        .bits_per_sample = (int)audio_resolve_bits_per_sample(config->bits_per_sample),
        .frame_samples = (int)audio_resolve_frame_samples(config->frame_samples),
        .mic_select = config->mic_select == 0 ? AUDIO_SERVICE_DEFAULT_MIC_SELECT : config->mic_select,
        .mic_gain_db = config->mic_gain_db <= 0.0f ? AUDIO_SERVICE_DEFAULT_MIC_GAIN_DB : config->mic_gain_db,
    };
}

static void audio_make_playback_codec_config(const audio_playback_config_t *config,
                                             audio_codec_output_config_t *out)
{
    if (config == NULL) {
        *out = (audio_codec_output_config_t){
            .sample_rate = AUDIO_SERVICE_DEFAULT_SAMPLE_RATE_HZ,
            .channels = AUDIO_SERVICE_DEFAULT_CHANNEL_COUNT,
            .bits_per_sample = AUDIO_SERVICE_DEFAULT_BITS_PER_SAMPLE,
            .default_volume = AUDIO_SERVICE_DEFAULT_VOLUME,
        };
        return;
    }

    *out = (audio_codec_output_config_t){
        .sample_rate = (int)audio_resolve_sample_rate(config->sample_rate_hz),
        .channels = (int)audio_resolve_channel_count(config->channel_count),
        .bits_per_sample = (int)audio_resolve_bits_per_sample(config->bits_per_sample),
        .default_volume = audio_resolve_volume(config->volume),
    };
}

static void audio_close_recording_locked(void)
{
    (void)audio_codec_input_close(&s_audio.input);
    s_audio.input_state = AUDIO_LINK_STATE_CLOSED;

    if (s_audio.record_file != NULL) {
        (void)fclose(s_audio.record_file);
        s_audio.record_file = NULL;
    }

    s_audio.record_buffer = NULL;
    s_audio.record_buffer_size = 0;
}

static void audio_close_playback_locked(void)
{
    (void)audio_codec_output_close(&s_audio.output);
    s_audio.output_state = AUDIO_LINK_STATE_CLOSED;

    if (s_audio.playback_file != NULL) {
        (void)fclose(s_audio.playback_file);
        s_audio.playback_file = NULL;
    }

    s_audio.playback_stop_requested = false;
}

static bool audio_playback_should_stop(void)
{
    audio_lock();
    bool stop = s_audio.playback_stop_requested;
    audio_unlock();
    return stop;
}

static void audio_add_played_bytes(size_t bytes)
{
    audio_lock();
    audio_account_output_write_locked(bytes);
    audio_unlock();
}

static void audio_finish_playback_task(audio_event_t event, esp_err_t error)
{
    audio_lock();
    audio_close_playback_locked();
    if (error != ESP_OK) {
        s_audio.output_state = AUDIO_LINK_STATE_ERROR;
    }
    s_audio.playback_task = NULL;
    audio_update_state_locked(error == ESP_OK ? audio_state_from_links_locked() : AUDIO_STATE_ERROR,
                              event,
                              error);
    audio_unlock();

    post_audio_service_event(event);
}

static void audio_playback_file_task(void *arg)
{
    (void)arg;

    uint8_t *buffer = malloc(AUDIO_SERVICE_FILE_CHUNK_BYTES);
    audio_event_t event = AUDIO_EVENT_PLAYBACK_STOPPED;
    esp_err_t error = ESP_OK;

    if (buffer == NULL) {
        audio_finish_playback_task(AUDIO_EVENT_PLAYBACK_FAILED, ESP_ERR_NO_MEM);
        vTaskDelete(NULL);
        return;
    }

    while (!audio_playback_should_stop()) {
        audio_lock();
        FILE *file = s_audio.playback_file;
        audio_unlock();

        if (file == NULL) {
            event = AUDIO_EVENT_PLAYBACK_FAILED;
            error = ESP_ERR_INVALID_STATE;
            break;
        }

        size_t read_bytes = fread(buffer, 1, AUDIO_SERVICE_FILE_CHUNK_BYTES, file);
        if (read_bytes > 0) {
            int write_ret = audio_codec_output_write(&s_audio.output, buffer, read_bytes, 1000);
            if (write_ret < 0) {
                event = AUDIO_EVENT_PLAYBACK_FAILED;
                error = audio_codec_err_to_esp((audio_codec_err_t)write_ret);
                break;
            }
            audio_add_played_bytes((size_t)write_ret);
        }

        if (read_bytes < AUDIO_SERVICE_FILE_CHUNK_BYTES) {
            if (ferror(file)) {
                event = AUDIO_EVENT_PLAYBACK_FAILED;
                error = ESP_FAIL;
            }
            break;
        }
    }

    free(buffer);
    audio_finish_playback_task(event, error);
    vTaskDelete(NULL);
}

void audio_service_set_event_callback(audio_service_event_cb_t event_cb, void *ctx)
{
    s_event_cb = event_cb;
    s_event_ctx = ctx;
}

esp_err_t audio_service_init(void)
{
    if (s_audio.initialized) {
        return ESP_OK;
    }

    s_lock = xSemaphoreCreateMutex();
    if (s_lock == NULL) {
        return ESP_ERR_NO_MEM;
    }

    memset(&s_audio, 0, sizeof(s_audio));
    s_audio.input_state = AUDIO_LINK_STATE_CLOSED;
    s_audio.output_state = AUDIO_LINK_STATE_CLOSED;
    s_audio.snapshot.state = AUDIO_STATE_IDLE;
    s_audio.snapshot.last_event = AUDIO_EVENT_NONE;
    s_audio.snapshot.record_target = AUDIO_RECORD_TARGET_MEMORY;
    s_audio.snapshot.sample_rate_hz = AUDIO_SERVICE_DEFAULT_SAMPLE_RATE_HZ;
    s_audio.snapshot.channel_count = AUDIO_SERVICE_DEFAULT_CHANNEL_COUNT;
    s_audio.snapshot.bits_per_sample = AUDIO_SERVICE_DEFAULT_BITS_PER_SAMPLE;
    s_audio.snapshot.frame_samples = AUDIO_SERVICE_DEFAULT_FRAME_SAMPLES;
    s_audio.snapshot.volume = AUDIO_SERVICE_DEFAULT_VOLUME;
    s_audio.snapshot.updated_at_ms = audio_now_ms();
    s_audio.initialized = true;

    ESP_LOGI(TAG, "audio service init ok");
    return ESP_OK;
}

esp_err_t audio_service_reset(void)
{
    if (!s_audio.initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    audio_lock();

    if (s_audio.playback_task != NULL) {
        s_audio.playback_stop_requested = true;
        audio_unlock();
        return ESP_ERR_INVALID_STATE;
    }

    audio_close_recording_locked();
    audio_close_playback_locked();
    audio_reset_link_stats_locked();
    s_audio.input_state = AUDIO_LINK_STATE_CLOSED;
    s_audio.output_state = AUDIO_LINK_STATE_CLOSED;
    s_audio.snapshot.last_error = ESP_OK;
    audio_update_derived_state_locked(AUDIO_EVENT_NONE, ESP_OK);

    audio_unlock();
    return ESP_OK;
}

esp_err_t audio_input_open(void)
{
    if (!s_audio.initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    audio_codec_input_config_t codec_config = {
        .sample_rate = AUDIO_SERVICE_DEFAULT_SAMPLE_RATE_HZ,
        .channels = AUDIO_SERVICE_DEFAULT_CHANNEL_COUNT,
        .bits_per_sample = AUDIO_SERVICE_DEFAULT_BITS_PER_SAMPLE,
        .frame_samples = AUDIO_SERVICE_DEFAULT_FRAME_SAMPLES,
        .mic_select = AUDIO_SERVICE_DEFAULT_MIC_SELECT,
        .mic_gain_db = AUDIO_SERVICE_DEFAULT_MIC_GAIN_DB,
    };

    audio_lock();

    if (s_audio.input_state == AUDIO_LINK_STATE_OPENED) {
        audio_unlock();
        return ESP_OK;
    }

    audio_codec_err_t audio_ret = audio_codec_input_open(&s_audio.input, &codec_config);
    if (audio_ret != AUDIO_CODEC_OK) {
        s_audio.input_state = AUDIO_LINK_STATE_ERROR;
        audio_update_state_locked(AUDIO_STATE_ERROR,
                                  AUDIO_EVENT_RECORD_FAILED,
                                  audio_codec_err_to_esp(audio_ret));
        audio_unlock();
        return audio_codec_err_to_esp(audio_ret);
    }

    memset(&s_audio.input_stats, 0, sizeof(s_audio.input_stats));
    s_audio.snapshot.record_target = AUDIO_RECORD_TARGET_MEMORY;
    s_audio.snapshot.recorded_bytes = 0;
    s_audio.snapshot.sample_rate_hz = (uint32_t)codec_config.sample_rate;
    s_audio.snapshot.channel_count = (uint8_t)codec_config.channels;
    s_audio.snapshot.bits_per_sample = (uint8_t)codec_config.bits_per_sample;
    s_audio.snapshot.frame_samples = (uint16_t)codec_config.frame_samples;
    s_audio.input_state = AUDIO_LINK_STATE_OPENED;
    audio_update_derived_state_locked(AUDIO_EVENT_RECORD_STARTED, ESP_OK);

    audio_unlock();
    return ESP_OK;
}

int audio_input_read(void *buffer, size_t size, uint32_t timeout_ms)
{
    if (!s_audio.initialized) {
        return AUDIO_CODEC_ERR_INVALID_STATE;
    }

    if (buffer == NULL || size == 0) {
        return AUDIO_CODEC_ERR_INVALID_ARG;
    }

    audio_lock();
    bool input_open = s_audio.input_state == AUDIO_LINK_STATE_OPENED;
    audio_unlock();

    if (!input_open) {
        return AUDIO_CODEC_ERR_INVALID_STATE;
    }

    int read_ret = audio_codec_input_read(&s_audio.input, buffer, size, timeout_ms);
    if (read_ret < 0) {
        esp_err_t error = audio_codec_err_to_esp((audio_codec_err_t)read_ret);
        audio_lock();
        audio_close_recording_locked();
        s_audio.input_state = AUDIO_LINK_STATE_ERROR;
        audio_update_state_locked(AUDIO_STATE_ERROR,
                                  AUDIO_EVENT_RECORD_FAILED,
                                  error);
        audio_unlock();
        return read_ret;
    }

    audio_lock();
    audio_account_input_read_locked(buffer, (size_t)read_ret);
    audio_unlock();
    return read_ret;
}

esp_err_t audio_input_close(void)
{
    if (!s_audio.initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    audio_lock();

    if (s_audio.input_state != AUDIO_LINK_STATE_OPENED) {
        audio_unlock();
        return ESP_OK;
    }

    audio_codec_err_t audio_ret = audio_codec_input_close(&s_audio.input);
    s_audio.input_state = audio_ret == AUDIO_CODEC_OK ? AUDIO_LINK_STATE_CLOSED : AUDIO_LINK_STATE_ERROR;
    s_audio.record_buffer = NULL;
    s_audio.record_buffer_size = 0;
    if (s_audio.record_file != NULL) {
        (void)fclose(s_audio.record_file);
        s_audio.record_file = NULL;
    }
    audio_update_state_locked(audio_ret == AUDIO_CODEC_OK ? audio_state_from_links_locked() : AUDIO_STATE_ERROR,
                              audio_ret == AUDIO_CODEC_OK ? AUDIO_EVENT_RECORD_STOPPED : AUDIO_EVENT_RECORD_FAILED,
                              audio_codec_err_to_esp(audio_ret));

    audio_unlock();
    return audio_codec_err_to_esp(audio_ret);
}

esp_err_t audio_output_open(void)
{
    if (!s_audio.initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    audio_codec_output_config_t codec_config;
    audio_make_playback_codec_config(NULL, &codec_config);

    audio_lock();

    if (s_audio.output_state == AUDIO_LINK_STATE_OPENED) {
        audio_unlock();
        return ESP_OK;
    }

    if (s_audio.playback_task != NULL) {
        audio_unlock();
        return ESP_ERR_INVALID_STATE;
    }

    audio_codec_err_t audio_ret = audio_codec_output_open(&s_audio.output, &codec_config);
    if (audio_ret != AUDIO_CODEC_OK) {
        s_audio.output_state = AUDIO_LINK_STATE_ERROR;
        audio_update_state_locked(AUDIO_STATE_ERROR,
                                  AUDIO_EVENT_PLAYBACK_FAILED,
                                  audio_codec_err_to_esp(audio_ret));
        audio_unlock();
        return audio_codec_err_to_esp(audio_ret);
    }

    memset(&s_audio.output_stats, 0, sizeof(s_audio.output_stats));
    s_audio.snapshot.played_bytes = 0;
    s_audio.snapshot.sample_rate_hz = (uint32_t)codec_config.sample_rate;
    s_audio.snapshot.channel_count = (uint8_t)codec_config.channels;
    s_audio.snapshot.bits_per_sample = (uint8_t)codec_config.bits_per_sample;
    s_audio.snapshot.volume = codec_config.default_volume;
    s_audio.output_state = AUDIO_LINK_STATE_OPENED;
    audio_update_derived_state_locked(AUDIO_EVENT_PLAYBACK_STARTED, ESP_OK);

    audio_unlock();
    return ESP_OK;
}

int audio_output_write(const void *data, size_t size, uint32_t timeout_ms)
{
    if (!s_audio.initialized) {
        return AUDIO_CODEC_ERR_INVALID_STATE;
    }

    if (data == NULL || size == 0) {
        return AUDIO_CODEC_ERR_INVALID_ARG;
    }

    audio_lock();
    bool output_open = s_audio.output_state == AUDIO_LINK_STATE_OPENED && s_audio.playback_task == NULL;
    audio_unlock();

    if (!output_open) {
        return AUDIO_CODEC_ERR_INVALID_STATE;
    }

    int write_ret = audio_codec_output_write(&s_audio.output, data, size, timeout_ms);
    if (write_ret < 0) {
        esp_err_t error = audio_codec_err_to_esp((audio_codec_err_t)write_ret);
        audio_lock();
        audio_close_playback_locked();
        s_audio.output_state = AUDIO_LINK_STATE_ERROR;
        audio_update_state_locked(AUDIO_STATE_ERROR,
                                  AUDIO_EVENT_PLAYBACK_FAILED,
                                  error);
        audio_unlock();
        return write_ret;
    }

    audio_lock();
    audio_account_output_write_locked((size_t)write_ret);
    audio_unlock();
    return write_ret;
}

esp_err_t audio_output_close(void)
{
    if (!s_audio.initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    audio_lock();

    if (s_audio.output_state != AUDIO_LINK_STATE_OPENED) {
        audio_unlock();
        return ESP_OK;
    }

    if (s_audio.playback_task != NULL) {
        s_audio.playback_stop_requested = true;
        audio_unlock();
        return ESP_OK;
    }

    audio_codec_err_t audio_ret = audio_codec_output_close(&s_audio.output);
    s_audio.output_state = audio_ret == AUDIO_CODEC_OK ? AUDIO_LINK_STATE_CLOSED : AUDIO_LINK_STATE_ERROR;
    if (s_audio.playback_file != NULL) {
        (void)fclose(s_audio.playback_file);
        s_audio.playback_file = NULL;
    }
    audio_update_state_locked(audio_ret == AUDIO_CODEC_OK ? audio_state_from_links_locked() : AUDIO_STATE_ERROR,
                              audio_ret == AUDIO_CODEC_OK ? AUDIO_EVENT_PLAYBACK_STOPPED : AUDIO_EVENT_PLAYBACK_FAILED,
                              audio_codec_err_to_esp(audio_ret));

    audio_unlock();
    return audio_codec_err_to_esp(audio_ret);
}

audio_service_state_t audio_get_state(void)
{
    audio_service_state_t state = {
        .input = AUDIO_LINK_STATE_CLOSED,
        .output = AUDIO_LINK_STATE_CLOSED,
    };

    audio_lock();
    state.input = s_audio.input_state;
    state.output = s_audio.output_state;
    audio_unlock();
    return state;
}

audio_link_state_t audio_input_get_state(void)
{
    audio_lock();
    audio_link_state_t state = s_audio.input_state;
    audio_unlock();
    return state;
}

audio_link_state_t audio_output_get_state(void)
{
    audio_lock();
    audio_link_state_t state = s_audio.output_state;
    audio_unlock();
    return state;
}

const char *audio_link_state_to_str(audio_link_state_t state)
{
    switch (state) {
    case AUDIO_LINK_STATE_CLOSED:
        return "CLOSED";
    case AUDIO_LINK_STATE_OPENED:
        return "OPENED";
    case AUDIO_LINK_STATE_ERROR:
        return "ERROR";
    default:
        return "UNKNOWN";
    }
}

audio_input_stats_t audio_get_input_stats(void)
{
    audio_lock();
    audio_input_stats_t stats = s_audio.input_stats;
    audio_unlock();
    return stats;
}

audio_output_stats_t audio_get_output_stats(void)
{
    audio_lock();
    audio_output_stats_t stats = s_audio.output_stats;
    audio_unlock();
    return stats;
}

esp_err_t audio_service_start_recording(const audio_record_config_t *config)
{
    if (!s_audio.initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    if (!audio_record_config_valid(config)) {
        audio_lock();
        audio_update_state_locked(AUDIO_STATE_ERROR,
                                  AUDIO_EVENT_RECORD_FAILED,
                                  ESP_ERR_INVALID_ARG);
        audio_unlock();
        post_audio_service_event(AUDIO_EVENT_RECORD_FAILED);
        return ESP_ERR_INVALID_ARG;
    }

    audio_codec_input_config_t codec_config;
    audio_make_record_codec_config(config, &codec_config);

    FILE *record_file = NULL;
    if (config->target == AUDIO_RECORD_TARGET_SD_FILE) {
        record_file = fopen(config->file_path, "wb");
        if (record_file == NULL) {
            audio_lock();
            audio_update_state_locked(AUDIO_STATE_ERROR,
                                      AUDIO_EVENT_RECORD_FAILED,
                                      ESP_FAIL);
            audio_unlock();
            post_audio_service_event(AUDIO_EVENT_RECORD_FAILED);
            return ESP_FAIL;
        }
    }

    audio_lock();

    if (s_audio.input_state == AUDIO_LINK_STATE_OPENED || s_audio.input_state == AUDIO_LINK_STATE_ERROR) {
        audio_unlock();
        if (record_file != NULL) {
            (void)fclose(record_file);
        }
        return ESP_ERR_INVALID_STATE;
    }

    audio_codec_err_t audio_ret = audio_codec_input_open(&s_audio.input, &codec_config);
    if (audio_ret != AUDIO_CODEC_OK) {
        if (record_file != NULL) {
            (void)fclose(record_file);
        }
        s_audio.input_state = AUDIO_LINK_STATE_ERROR;
        audio_update_state_locked(AUDIO_STATE_ERROR,
                                  AUDIO_EVENT_RECORD_FAILED,
                                  audio_codec_err_to_esp(audio_ret));
        audio_unlock();
        post_audio_service_event(AUDIO_EVENT_RECORD_FAILED);
        return audio_codec_err_to_esp(audio_ret);
    }

    s_audio.record_file = record_file;
    s_audio.record_buffer = config->buffer;
    s_audio.record_buffer_size = config->buffer_size;
    s_audio.snapshot.record_target = config->target;
    s_audio.snapshot.recorded_bytes = 0;
    memset(&s_audio.input_stats, 0, sizeof(s_audio.input_stats));
    if (s_audio.output_state != AUDIO_LINK_STATE_OPENED) {
        s_audio.snapshot.played_bytes = 0;
    }
    s_audio.snapshot.sample_rate_hz = (uint32_t)codec_config.sample_rate;
    s_audio.snapshot.channel_count = (uint8_t)codec_config.channels;
    s_audio.snapshot.bits_per_sample = (uint8_t)codec_config.bits_per_sample;
    s_audio.snapshot.frame_samples = (uint16_t)codec_config.frame_samples;
    s_audio.input_state = AUDIO_LINK_STATE_OPENED;
    audio_update_derived_state_locked(AUDIO_EVENT_RECORD_STARTED, ESP_OK);

    audio_unlock();

    ESP_LOGI(TAG, "recording started sr=%lu ch=%u bits=%u target=%d",
             (unsigned long)s_audio.snapshot.sample_rate_hz,
             s_audio.snapshot.channel_count,
             s_audio.snapshot.bits_per_sample,
             (int)config->target);
    post_audio_service_event(AUDIO_EVENT_RECORD_STARTED);
    return ESP_OK;
}

int audio_service_read_recording(void *buffer, size_t size, uint32_t timeout_ms)
{
    if (!s_audio.initialized) {
        return AUDIO_CODEC_ERR_INVALID_STATE;
    }

    if (size == 0) {
        return AUDIO_CODEC_ERR_INVALID_ARG;
    }

    uint8_t scratch[AUDIO_SERVICE_FILE_CHUNK_BYTES];
    void *read_buffer = buffer;
    size_t read_size = size;
    bool write_file = false;

    audio_lock();

    if (s_audio.input_state != AUDIO_LINK_STATE_OPENED) {
        audio_unlock();
        return AUDIO_CODEC_ERR_INVALID_STATE;
    }

    if (read_buffer == NULL) {
        if (s_audio.snapshot.record_target == AUDIO_RECORD_TARGET_MEMORY) {
            if (s_audio.record_buffer == NULL) {
                audio_unlock();
                return AUDIO_CODEC_ERR_INVALID_ARG;
            }

            if (s_audio.snapshot.recorded_bytes >= s_audio.record_buffer_size) {
                audio_unlock();
                return 0;
            }

            size_t remaining = s_audio.record_buffer_size - s_audio.snapshot.recorded_bytes;
            if (read_size > remaining) {
                read_size = remaining;
            }
            read_buffer = s_audio.record_buffer + s_audio.snapshot.recorded_bytes;
        } else {
            if (s_audio.record_file == NULL) {
                audio_unlock();
                return AUDIO_CODEC_ERR_INVALID_STATE;
            }

            if (read_size > sizeof(scratch)) {
                read_size = sizeof(scratch);
            }
            read_buffer = scratch;
            write_file = true;
        }
    }

    int read_ret = audio_codec_input_read(&s_audio.input, read_buffer, read_size, timeout_ms);
    if (read_ret < 0) {
        esp_err_t error = audio_codec_err_to_esp((audio_codec_err_t)read_ret);
        audio_close_recording_locked();
        s_audio.input_state = AUDIO_LINK_STATE_ERROR;
        audio_update_state_locked(AUDIO_STATE_ERROR,
                                  AUDIO_EVENT_RECORD_FAILED,
                                  error);
        audio_unlock();
        post_audio_service_event(AUDIO_EVENT_RECORD_FAILED);
        return read_ret;
    }

    if (write_file && read_ret > 0) {
        size_t written = fwrite(read_buffer, 1, (size_t)read_ret, s_audio.record_file);
        if (written != (size_t)read_ret) {
            audio_close_recording_locked();
            s_audio.input_state = AUDIO_LINK_STATE_ERROR;
            audio_update_state_locked(AUDIO_STATE_ERROR,
                                      AUDIO_EVENT_RECORD_FAILED,
                                      ESP_FAIL);
            audio_unlock();
            post_audio_service_event(AUDIO_EVENT_RECORD_FAILED);
            return AUDIO_CODEC_ERR_IO;
        }
    }

    audio_account_input_read_locked(read_buffer, (size_t)read_ret);
    audio_unlock();
    return read_ret;
}

esp_err_t audio_service_stop_recording(void)
{
    if (!s_audio.initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    audio_lock();

    if (s_audio.input_state != AUDIO_LINK_STATE_OPENED) {
        audio_unlock();
        return ESP_ERR_INVALID_STATE;
    }

    audio_codec_err_t audio_ret = audio_codec_input_close(&s_audio.input);
    if (s_audio.record_file != NULL) {
        (void)fclose(s_audio.record_file);
        s_audio.record_file = NULL;
    }
    s_audio.record_buffer = NULL;
    s_audio.record_buffer_size = 0;

    if (audio_ret != AUDIO_CODEC_OK) {
        s_audio.input_state = AUDIO_LINK_STATE_ERROR;
        audio_update_state_locked(AUDIO_STATE_ERROR,
                                  AUDIO_EVENT_RECORD_FAILED,
                                  audio_codec_err_to_esp(audio_ret));
        audio_unlock();
        post_audio_service_event(AUDIO_EVENT_RECORD_FAILED);
        return audio_codec_err_to_esp(audio_ret);
    }

    s_audio.input_state = AUDIO_LINK_STATE_CLOSED;
    audio_update_derived_state_locked(AUDIO_EVENT_RECORD_STOPPED, ESP_OK);

    audio_unlock();

    ESP_LOGI(TAG, "recording stopped bytes=%u", (unsigned int)s_audio.snapshot.recorded_bytes);
    post_audio_service_event(AUDIO_EVENT_RECORD_STOPPED);
    return ESP_OK;
}

esp_err_t audio_service_fail_recording(esp_err_t reason)
{
    if (!s_audio.initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    if (reason == ESP_OK) {
        reason = ESP_FAIL;
    }

    audio_lock();
    audio_close_recording_locked();
    s_audio.input_state = AUDIO_LINK_STATE_ERROR;
    audio_update_state_locked(AUDIO_STATE_ERROR,
                              AUDIO_EVENT_RECORD_FAILED,
                              reason);
    audio_unlock();

    ESP_LOGW(TAG, "recording failed: %s", esp_err_to_name(reason));
    post_audio_service_event(AUDIO_EVENT_RECORD_FAILED);
    return ESP_OK;
}

esp_err_t audio_service_start_playback(const audio_playback_config_t *config)
{
    if (!s_audio.initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    audio_codec_output_config_t codec_config;
    audio_make_playback_codec_config(config, &codec_config);

    audio_lock();

    if (s_audio.output_state == AUDIO_LINK_STATE_OPENED ||
        s_audio.output_state == AUDIO_LINK_STATE_ERROR ||
        s_audio.playback_task != NULL) {
        audio_unlock();
        return ESP_ERR_INVALID_STATE;
    }

    audio_codec_err_t audio_ret = audio_codec_output_open(&s_audio.output, &codec_config);
    if (audio_ret != AUDIO_CODEC_OK) {
        s_audio.output_state = AUDIO_LINK_STATE_ERROR;
        audio_update_state_locked(AUDIO_STATE_ERROR,
                                  AUDIO_EVENT_PLAYBACK_FAILED,
                                  audio_codec_err_to_esp(audio_ret));
        audio_unlock();
        post_audio_service_event(AUDIO_EVENT_PLAYBACK_FAILED);
        return audio_codec_err_to_esp(audio_ret);
    }

    if (s_audio.input_state != AUDIO_LINK_STATE_OPENED) {
        s_audio.snapshot.recorded_bytes = 0;
    }
    s_audio.snapshot.played_bytes = 0;
    memset(&s_audio.output_stats, 0, sizeof(s_audio.output_stats));
    s_audio.snapshot.sample_rate_hz = (uint32_t)codec_config.sample_rate;
    s_audio.snapshot.channel_count = (uint8_t)codec_config.channels;
    s_audio.snapshot.bits_per_sample = (uint8_t)codec_config.bits_per_sample;
    s_audio.snapshot.volume = codec_config.default_volume;
    s_audio.output_state = AUDIO_LINK_STATE_OPENED;
    audio_update_derived_state_locked(AUDIO_EVENT_PLAYBACK_STARTED, ESP_OK);

    audio_unlock();

    ESP_LOGI(TAG, "playback started sr=%lu ch=%u bits=%u vol=%d",
             (unsigned long)s_audio.snapshot.sample_rate_hz,
             s_audio.snapshot.channel_count,
             s_audio.snapshot.bits_per_sample,
             s_audio.snapshot.volume);
    return ESP_OK;
}

int audio_service_write_playback(const void *data, size_t size, uint32_t timeout_ms)
{
    if (!s_audio.initialized) {
        return AUDIO_CODEC_ERR_INVALID_STATE;
    }

    if (data == NULL || size == 0) {
        return AUDIO_CODEC_ERR_INVALID_ARG;
    }

    audio_lock();

    if (s_audio.output_state != AUDIO_LINK_STATE_OPENED || s_audio.playback_task != NULL) {
        audio_unlock();
        return AUDIO_CODEC_ERR_INVALID_STATE;
    }

    int write_ret = audio_codec_output_write(&s_audio.output, data, size, timeout_ms);
    if (write_ret < 0) {
        esp_err_t error = audio_codec_err_to_esp((audio_codec_err_t)write_ret);
        audio_close_playback_locked();
        s_audio.output_state = AUDIO_LINK_STATE_ERROR;
        audio_update_state_locked(AUDIO_STATE_ERROR,
                                  AUDIO_EVENT_PLAYBACK_FAILED,
                                  error);
        audio_unlock();
        post_audio_service_event(AUDIO_EVENT_PLAYBACK_FAILED);
        return write_ret;
    }

    audio_account_output_write_locked((size_t)write_ret);
    audio_unlock();
    return write_ret;
}

esp_err_t audio_service_start_playback_file(const char *file_path)
{
    if (!s_audio.initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    if (file_path == NULL || file_path[0] == '\0') {
        audio_lock();
        audio_update_state_locked(AUDIO_STATE_ERROR,
                                  AUDIO_EVENT_PLAYBACK_FAILED,
                                  ESP_ERR_INVALID_ARG);
        audio_unlock();
        post_audio_service_event(AUDIO_EVENT_PLAYBACK_FAILED);
        return ESP_ERR_INVALID_ARG;
    }

    FILE *file = fopen(file_path, "rb");
    if (file == NULL) {
        audio_lock();
        audio_update_state_locked(AUDIO_STATE_ERROR,
                                  AUDIO_EVENT_PLAYBACK_FAILED,
                                  ESP_FAIL);
        audio_unlock();
        post_audio_service_event(AUDIO_EVENT_PLAYBACK_FAILED);
        return ESP_FAIL;
    }

    audio_codec_output_config_t codec_config;
    audio_make_playback_codec_config(NULL, &codec_config);

    audio_lock();

    if (s_audio.output_state == AUDIO_LINK_STATE_OPENED ||
        s_audio.output_state == AUDIO_LINK_STATE_ERROR ||
        s_audio.playback_task != NULL) {
        audio_unlock();
        (void)fclose(file);
        return ESP_ERR_INVALID_STATE;
    }

    audio_codec_err_t audio_ret = audio_codec_output_open(&s_audio.output, &codec_config);
    if (audio_ret != AUDIO_CODEC_OK) {
        (void)fclose(file);
        s_audio.output_state = AUDIO_LINK_STATE_ERROR;
        audio_update_state_locked(AUDIO_STATE_ERROR,
                                  AUDIO_EVENT_PLAYBACK_FAILED,
                                  audio_codec_err_to_esp(audio_ret));
        audio_unlock();
        post_audio_service_event(AUDIO_EVENT_PLAYBACK_FAILED);
        return audio_codec_err_to_esp(audio_ret);
    }

    s_audio.playback_file = file;
    s_audio.playback_stop_requested = false;
    s_audio.snapshot.played_bytes = 0;
    memset(&s_audio.output_stats, 0, sizeof(s_audio.output_stats));
    s_audio.snapshot.sample_rate_hz = (uint32_t)codec_config.sample_rate;
    s_audio.snapshot.channel_count = (uint8_t)codec_config.channels;
    s_audio.snapshot.bits_per_sample = (uint8_t)codec_config.bits_per_sample;
    s_audio.snapshot.volume = codec_config.default_volume;
    s_audio.output_state = AUDIO_LINK_STATE_OPENED;
    audio_update_derived_state_locked(AUDIO_EVENT_PLAYBACK_STARTED, ESP_OK);

    BaseType_t task_ret = xTaskCreate(audio_playback_file_task,
                                      "audio_play_file",
                                      AUDIO_SERVICE_PLAYBACK_TASK_STACK,
                                      NULL,
                                      AUDIO_SERVICE_PLAYBACK_TASK_PRIORITY,
                                      &s_audio.playback_task);
    if (task_ret != pdPASS) {
        audio_close_playback_locked();
        s_audio.output_state = AUDIO_LINK_STATE_ERROR;
        audio_update_state_locked(AUDIO_STATE_ERROR,
                                  AUDIO_EVENT_PLAYBACK_FAILED,
                                  ESP_ERR_NO_MEM);
        audio_unlock();
        post_audio_service_event(AUDIO_EVENT_PLAYBACK_FAILED);
        return ESP_ERR_NO_MEM;
    }

    audio_unlock();

    ESP_LOGI(TAG, "playback file started: %s", file_path);
    return ESP_OK;
}

esp_err_t audio_service_stop_playback(void)
{
    if (!s_audio.initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    audio_lock();

    if (s_audio.output_state != AUDIO_LINK_STATE_OPENED) {
        audio_unlock();
        return ESP_ERR_INVALID_STATE;
    }

    if (s_audio.playback_task != NULL) {
        s_audio.playback_stop_requested = true;
        audio_unlock();
        return ESP_OK;
    }

    audio_codec_err_t audio_ret = audio_codec_output_close(&s_audio.output);
    if (audio_ret != AUDIO_CODEC_OK) {
        s_audio.output_state = AUDIO_LINK_STATE_ERROR;
        audio_update_state_locked(AUDIO_STATE_ERROR,
                                  AUDIO_EVENT_PLAYBACK_FAILED,
                                  audio_codec_err_to_esp(audio_ret));
        audio_unlock();
        post_audio_service_event(AUDIO_EVENT_PLAYBACK_FAILED);
        return audio_codec_err_to_esp(audio_ret);
    }

    s_audio.output_state = AUDIO_LINK_STATE_CLOSED;
    audio_update_derived_state_locked(AUDIO_EVENT_PLAYBACK_STOPPED, ESP_OK);

    audio_unlock();

    ESP_LOGI(TAG, "playback stopped");
    post_audio_service_event(AUDIO_EVENT_PLAYBACK_STOPPED);
    return ESP_OK;
}

esp_err_t audio_service_set_volume(int volume)
{
    if (!s_audio.initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    audio_lock();

    audio_codec_err_t audio_ret = audio_codec_output_set_volume(&s_audio.output, volume);
    if (audio_ret == AUDIO_CODEC_OK) {
        s_audio.snapshot.volume = s_audio.output.volume;
        s_audio.snapshot.updated_at_ms = audio_now_ms();
    }

    audio_unlock();
    return audio_codec_err_to_esp(audio_ret);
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

bool audio_service_is_recording(void)
{
    audio_lock();
    bool recording = s_audio.input_state == AUDIO_LINK_STATE_OPENED;
    audio_unlock();
    return recording;
}

bool audio_service_is_busy(void)
{
    audio_lock();
    bool busy = s_audio.input_state == AUDIO_LINK_STATE_OPENED ||
                s_audio.output_state == AUDIO_LINK_STATE_OPENED;
    audio_unlock();
    return busy;
}
