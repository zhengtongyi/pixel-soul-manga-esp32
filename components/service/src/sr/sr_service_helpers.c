#include "sr_service_internal.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>

#include "esp_log.h"
#include "esp_timer.h"

static const char *TAG = "sr_service";
static float s_sr_mic_gain_db = SR_SERVICE_MIC_GAIN_DB;

int64_t sr_now_ms(void)
{
    return esp_timer_get_time() / 1000;
}

void sr_lock(void)
{
    if (s_sr.lock != NULL) {
        xSemaphoreTake(s_sr.lock, portMAX_DELAY);
    }
}

void sr_unlock(void)
{
    if (s_sr.lock != NULL) {
        xSemaphoreGive(s_sr.lock);
    }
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

void update_state_locked(sr_service_state_t state)
{
    s_sr.snapshot.state = state;
}

void clear_runtime_state_locked(void)
{
    stream_ring_reset_locked();
}

void emit_event(sr_service_event_t event)
{
    sr_service_event_cb_t cb = s_sr.event_cb;
    void *ctx = s_sr.event_ctx;

    if (cb != NULL) {
        cb(event, ctx);
    }
}

void set_error_locked(esp_err_t error)
{
    s_sr.snapshot.last_error = error == ESP_OK ? ESP_FAIL : error;
    update_state_locked(SR_SERVICE_STATE_ERROR);
}

void free_buffers(void)
{
    free(s_sr.stream_ring);
    s_sr.stream_ring = NULL;
    s_sr.stream_capacity = 0;
    s_sr.stream_size = 0;
    s_sr.stream_read = 0;
    s_sr.stream_write = 0;
    s_sr.stream_dropped_bytes = 0;
    s_sr.last_stream_drop_log_ms = 0;
}

static bool sr_backend_available(void)
{
#if defined(SR_SERVICE_ESP_SR_ENABLED) || defined(SR_SERVICE_HOST_TEST)
    return true;
#else
    return false;
#endif
}

void copy_text_config(sr_service_config_t *dst, const sr_service_config_t *src)
{
    *dst = *src;
    if (dst->model_partition_label == NULL) {
        dst->model_partition_label = SR_SERVICE_MODEL_PARTITION_LABEL;
    }
    if (dst->wakenet_model_name == NULL) {
        dst->wakenet_model_name = SR_SERVICE_WAKENET_MODEL_NAME;
    }
}

esp_err_t alloc_buffers_locked(void)
{
    free_buffers();

    if (!s_sr.config.enable_wake_word) {
        return ESP_OK;
    }

    s_sr.stream_capacity = SR_SERVICE_STREAM_RING_BYTES;
    s_sr.stream_ring = calloc(1, s_sr.stream_capacity);
    if (s_sr.stream_ring == NULL) {
        free_buffers();
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

void stream_ring_reset_locked(void)
{
    s_sr.stream_size = 0;
    s_sr.stream_read = 0;
    s_sr.stream_write = 0;
    s_sr.stream_dropped_bytes = 0;
}

static void stream_ring_drop_old_locked(size_t bytes)
{
    if (s_sr.stream_capacity == 0 || bytes == 0) {
        return;
    }

    if (bytes > s_sr.stream_size) {
        bytes = s_sr.stream_size;
    }
    s_sr.stream_read = (s_sr.stream_read + bytes) % s_sr.stream_capacity;
    s_sr.stream_size -= bytes;
    s_sr.stream_dropped_bytes += bytes;
}

static void log_stream_drop_locked(void)
{
    int64_t now_ms = sr_now_ms();

    if (s_sr.stream_dropped_bytes == 0 ||
        now_ms - s_sr.last_stream_drop_log_ms < SR_SERVICE_STREAM_DROP_LOG_MS) {
        return;
    }

    ESP_LOGW(TAG,
             "stream ring dropped old pcm bytes=%u capacity=%u",
             (unsigned)s_sr.stream_dropped_bytes,
             (unsigned)s_sr.stream_capacity);
    s_sr.stream_dropped_bytes = 0;
    s_sr.last_stream_drop_log_ms = now_ms;
}

void stream_ring_write_locked(const void *pcm, size_t bytes)
{
    const uint8_t *src = (const uint8_t *)pcm;

    if (s_sr.stream_ring == NULL || s_sr.stream_capacity == 0 ||
        pcm == NULL || bytes == 0) {
        return;
    }

    if (bytes >= s_sr.stream_capacity) {
        src += bytes - s_sr.stream_capacity;
        s_sr.stream_dropped_bytes += s_sr.stream_size + bytes - s_sr.stream_capacity;
        s_sr.stream_size = 0;
        s_sr.stream_read = 0;
        s_sr.stream_write = 0;
        bytes = s_sr.stream_capacity;
    } else if (bytes > s_sr.stream_capacity - s_sr.stream_size) {
        stream_ring_drop_old_locked(bytes - (s_sr.stream_capacity - s_sr.stream_size));
    }

    size_t first = s_sr.stream_capacity - s_sr.stream_write;
    if (first > bytes) {
        first = bytes;
    }
    memcpy(s_sr.stream_ring + s_sr.stream_write, src, first);
    if (bytes > first) {
        memcpy(s_sr.stream_ring, src + first, bytes - first);
    }
    s_sr.stream_write = (s_sr.stream_write + bytes) % s_sr.stream_capacity;
    s_sr.stream_size += bytes;
    log_stream_drop_locked();
}

esp_err_t start_audio_input_if_needed_locked(void)
{
    if (!s_sr.config.enable_wake_word) {
        return ESP_OK;
    }
    if (!sr_backend_available()) {
        ESP_LOGW(TAG, "ESP-SR backend is disabled; skip microphone claim");
        return ESP_ERR_NOT_SUPPORTED;
    }

    audio_input_config_t input = {
        .sample_rate_hz = SR_SERVICE_SAMPLE_RATE_HZ,
        .channel_count = SR_SERVICE_INPUT_CHANNEL_COUNT,
        .bits_per_sample = SR_SERVICE_BITS_PER_SAMPLE,
        .frame_samples = SR_SERVICE_FRAME_SAMPLES,
        .mic_select = AUDIO_SERVICE_SR_AEC_MIC_SELECT,
        .mic_gain_db = s_sr_mic_gain_db,
    };

    ESP_LOGI(TAG, "SR audio input mic_gain=%d dB", (int)s_sr_mic_gain_db);
    return audio_service_start_input(&input, &s_sr.input_token);
}

#ifdef TEST_SR_WAKE_SMOKE_ENABLED
void sr_service_test_set_mic_gain_db(float gain_db)
{
    s_sr_mic_gain_db = gain_db;
}
#endif

void stop_audio_input_if_needed(void)
{
    if (s_sr.config.enable_wake_word && s_sr.input_token != AUDIO_SERVICE_TOKEN_NONE) {
        (void)audio_service_stop_input(&s_sr.input_token);
    }
}

void update_levels_locked(const void *pcm, size_t bytes)
{
    const int16_t *samples = (const int16_t *)pcm;
    size_t sample_count = bytes / sizeof(int16_t);
    uint64_t sum_squares = 0;
    int32_t peak_abs = 0;

    if (pcm == NULL || bytes == 0 || (bytes % sizeof(int16_t)) != 0) {
        s_sr.snapshot.rms = 0;
        s_sr.snapshot.peak = 0;
        return;
    }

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

    s_sr.snapshot.rms = sample_count == 0 ? 0 : isqrt_u64(sum_squares / sample_count);
    s_sr.snapshot.peak = (int16_t)peak_abs;
}
