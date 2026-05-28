#include "sr_service_internal.h"

#include <limits.h>

#include "esp_log.h"
#include "esp_timer.h"

static const char *TAG = "sr_service";
static float s_sr_mic_gain_db = SR_SERVICE_MIC_GAIN_DB;

#define SR_SERVICE_TDM_TRACE_INTERVAL_MS 250
#define SR_SERVICE_AFE_TRACE_INTERVAL_MS 250

typedef struct {
    uint64_t sums[SR_SERVICE_INPUT_CHANNEL_COUNT];
    uint32_t peaks[SR_SERVICE_INPUT_CHANNEL_COUNT];
    size_t frames;
} sr_tdm_metrics_t;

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

static void fill_tdm_metrics(sr_tdm_metrics_t *metrics, const int16_t *pcm, size_t samples)
{
    if (metrics == NULL || pcm == NULL) {
        return;
    }

    size_t frames = samples / SR_SERVICE_INPUT_CHANNEL_COUNT;
    for (size_t frame = 0; frame < frames; ++frame) {
        for (size_t slot = 0; slot < SR_SERVICE_INPUT_CHANNEL_COUNT; ++slot) {
            int32_t sample = pcm[frame * SR_SERVICE_INPUT_CHANNEL_COUNT + slot];
            int32_t sample_abs = sample < 0 ? -sample : sample;

            if (sample_abs > INT16_MAX) {
                sample_abs = INT16_MAX;
            }
            if ((uint32_t)sample_abs > metrics->peaks[slot]) {
                metrics->peaks[slot] = (uint32_t)sample_abs;
            }
            metrics->sums[slot] += (uint64_t)((int64_t)sample * (int64_t)sample);
        }
    }
    metrics->frames += frames;
}

static uint32_t tdm_rms_at(const sr_tdm_metrics_t *metrics, size_t slot)
{
    if (metrics == NULL || metrics->frames == 0 || slot >= SR_SERVICE_INPUT_CHANNEL_COUNT) {
        return 0;
    }
    return isqrt_u64(metrics->sums[slot] / metrics->frames);
}

void log_tdm_trace_if_needed(const void *pcm, size_t bytes)
{
    bool output_active = audio_service_is_output_active();
    int64_t now_ms;
    sr_tdm_metrics_t metrics = {0};

    if (!output_active || pcm == NULL || bytes == 0 || (bytes % sizeof(int16_t)) != 0) {
        return;
    }

    now_ms = sr_now_ms();
    if (now_ms - s_sr.last_tdm_log_ms < SR_SERVICE_TDM_TRACE_INTERVAL_MS) {
        return;
    }
    s_sr.last_tdm_log_ms = now_ms;

    fill_tdm_metrics(&metrics, (const int16_t *)pcm, bytes / sizeof(int16_t));
    ESP_LOGI(TAG,
             "tdm trace output=1 rms=[%lu,%lu,%lu,%lu] peak=[%lu,%lu,%lu,%lu]",
             (unsigned long)tdm_rms_at(&metrics, 0),
             (unsigned long)tdm_rms_at(&metrics, 1),
             (unsigned long)tdm_rms_at(&metrics, 2),
             (unsigned long)tdm_rms_at(&metrics, 3),
             (unsigned long)metrics.peaks[0],
             (unsigned long)metrics.peaks[1],
             (unsigned long)metrics.peaks[2],
             (unsigned long)metrics.peaks[3]);
}

void log_afe_trace_if_needed(const void *pcm, size_t bytes)
{
    bool output_active = audio_service_is_output_active();
    int64_t now_ms;
    uint64_t sum_squares = 0;
    uint32_t peak = 0;

    if (!output_active || pcm == NULL || bytes == 0 ||
        (bytes % sizeof(int16_t)) != 0) {
        return;
    }

    now_ms = sr_now_ms();
    if (now_ms - s_sr.last_afe_log_ms < SR_SERVICE_AFE_TRACE_INTERVAL_MS) {
        return;
    }
    s_sr.last_afe_log_ms = now_ms;

    const int16_t *samples = (const int16_t *)pcm;
    size_t sample_count = bytes / sizeof(int16_t);
    for (size_t i = 0; i < sample_count; ++i) {
        int32_t sample = samples[i];
        int32_t sample_abs = sample < 0 ? -sample : sample;
        if (sample_abs > INT16_MAX) {
            sample_abs = INT16_MAX;
        }
        if ((uint32_t)sample_abs > peak) {
            peak = (uint32_t)sample_abs;
        }
        sum_squares += (uint64_t)((int64_t)sample * (int64_t)sample);
    }

    ESP_LOGI(TAG,
             "afe trace output=1 rms=%lu peak=%lu bytes=%u",
             (unsigned long)(sample_count == 0 ? 0 : isqrt_u64(sum_squares / sample_count)),
             (unsigned long)peak,
             (unsigned)bytes);
}

bool sr_run_state_is_started(sr_run_state_t state)
{
    return state != SR_RUN_STOPPED;
}

bool sr_run_state_is_enabled(sr_run_state_t state)
{
    return state == SR_RUN_LISTENING || state == SR_RUN_STREAMING;
}

bool sr_run_state_is_streaming(sr_run_state_t state)
{
    return state == SR_RUN_STREAMING;
}

static sr_service_state_t sr_snapshot_state_from_run_state(sr_run_state_t state)
{
    switch (state) {
    case SR_RUN_STOPPED:
        return SR_SERVICE_STATE_DISABLED;
    case SR_RUN_PAUSED:
        return SR_SERVICE_STATE_PAUSED;
    case SR_RUN_LISTENING:
        return SR_SERVICE_STATE_LISTENING;
    case SR_RUN_STREAMING:
        return SR_SERVICE_STATE_WAKE_DETECTED;
    case SR_RUN_ERROR:
        return SR_SERVICE_STATE_ERROR;
    default:
        return SR_SERVICE_STATE_ERROR;
    }
}

void sr_enter_paused_locked(void)
{
    s_sr.run_state = SR_RUN_PAUSED;
    sr_stream_reset_locked();
}

void sr_enter_listening_locked(void)
{
    s_sr.run_state = SR_RUN_LISTENING;
    s_sr.reset_afe_on_resume = true;
    sr_stream_reset_locked();
}

bool sr_enter_streaming_locked(int64_t now_ms)
{
    if (s_sr.run_state != SR_RUN_LISTENING || !s_sr.config.enable_wake_word) {
        return false;
    }
    if (s_sr.last_wake_ms > 0 &&
        (now_ms - s_sr.last_wake_ms) * 1000 < SR_SERVICE_WAKE_DEDUP_US) {
        return false;
    }

    s_sr.last_wake_ms = now_ms;
    s_sr.last_error = ESP_OK;
    s_sr.run_state = SR_RUN_STREAMING;
    sr_stream_reset_locked();
    return true;
}

void sr_enter_error_locked(esp_err_t error)
{
    s_sr.last_error = error == ESP_OK ? ESP_FAIL : error;
    s_sr.run_state = SR_RUN_ERROR;
}

sr_service_snapshot_t sr_snapshot_build_locked(void)
{
    return (sr_service_snapshot_t){
        .state = sr_snapshot_state_from_run_state(s_sr.run_state),
        .wake_ready = s_sr.config.enable_wake_word && sr_run_state_is_started(s_sr.run_state),
        .active = sr_run_state_is_enabled(s_sr.run_state),
        .last_error = s_sr.last_error,
        .last_wake_ms = s_sr.last_wake_ms,
        .rms = s_sr.rms,
        .peak = s_sr.peak,
    };
}

void emit_event(sr_service_event_t event)
{
    sr_service_event_cb_t cb = s_sr.event_cb;
    void *ctx = s_sr.event_ctx;

    if (cb != NULL) {
        cb(event, ctx);
    }
}

void free_buffers(void)
{
    if (s_sr.run_state == SR_RUN_STREAMING) {
        sr_enter_paused_locked();
    } else {
        sr_stream_reset_locked();
    }
    s_sr.last_ringbuf_drop_log_ms = 0;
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
    return ESP_OK;
}

void sr_stream_reset_locked(void)
{
    if (s_sr.config.audio_tx_ringbuf != NULL) {
        (void)rb_reset(s_sr.config.audio_tx_ringbuf);
    }
    s_sr.ringbuf_dropped_bytes = 0;
}

static void log_ringbuf_drop_locked(void)
{
    int64_t now_ms = sr_now_ms();

    if (s_sr.ringbuf_dropped_bytes == 0 ||
        now_ms - s_sr.last_ringbuf_drop_log_ms < SR_SERVICE_RINGBUF_DROP_LOG_MS) {
        return;
    }

    ESP_LOGW(TAG,
             "audio tx ringbuf dropped pcm bytes=%u",
             (unsigned)s_sr.ringbuf_dropped_bytes);
    s_sr.ringbuf_dropped_bytes = 0;
    s_sr.last_ringbuf_drop_log_ms = now_ms;
}

void sr_stream_write_locked(const void *pcm, size_t bytes)
{
    if (s_sr.config.audio_tx_ringbuf == NULL || pcm == NULL || bytes == 0) {
        return;
    }

    /* 保持 PCM frame 原子性：空间不足时整帧丢弃，避免上层消费者读到半帧。 */
    if (rb_bytes_available(s_sr.config.audio_tx_ringbuf) < (int)bytes) {
        s_sr.ringbuf_dropped_bytes += bytes;
        log_ringbuf_drop_locked();
        return;
    }

    int written = rb_write(s_sr.config.audio_tx_ringbuf, (char *)pcm, (int)bytes, 0);
    if (written != (int)bytes) {
        s_sr.ringbuf_dropped_bytes += bytes;
        log_ringbuf_drop_locked();
    }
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
        s_sr.rms = 0;
        s_sr.peak = 0;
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

    s_sr.rms = sample_count == 0 ? 0 : isqrt_u64(sum_squares / sample_count);
    s_sr.peak = (int16_t)peak_abs;
}
