#include "sr_service_internal.h"

#include <stdlib.h>
#include <string.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#ifdef SR_SERVICE_ESP_SR_ENABLED
#include "esp_afe_config.h"
#include "esp_wn_iface.h"
#include "model_path.h"
#endif

static const char *TAG = "sr_service";

sr_service_ctx_t s_sr;

#ifdef SR_SERVICE_ESP_SR_ENABLED
#define SR_SERVICE_TDM_TRACE_INTERVAL_MS 250
#define SR_SERVICE_AFE_TRACE_INTERVAL_MS 250
#define SR_SERVICE_AEC_MODE AEC_MODE_FD_HIGH_PERF
#define SR_SERVICE_AEC_MODE_NAME "FD_HIGH_PERF"
#define SR_SERVICE_AEC_FILTER_LENGTH 4
#define SR_SERVICE_AEC_NLP_LEVEL AEC_NLP_LEVEL_VERYAGGR
#define SR_SERVICE_AEC_NLP_LEVEL_NAME "VERYAGGR"

typedef struct {
    uint64_t sums[SR_SERVICE_INPUT_CHANNEL_COUNT];
    uint32_t peaks[SR_SERVICE_INPUT_CHANNEL_COUNT];
    size_t frames;
} sr_tdm_metrics_t;

static uint32_t sr_isqrt_u64(uint64_t value)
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
    return sr_isqrt_u64(metrics->sums[slot] / metrics->frames);
}

static void log_tdm_trace_if_needed(const void *pcm, size_t bytes)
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

static void log_afe_trace_if_needed(const void *pcm, size_t bytes)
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
             (unsigned long)(sample_count == 0 ? 0 : sr_isqrt_u64(sum_squares / sample_count)),
             (unsigned long)peak,
             (unsigned)bytes);
}
#endif

static esp_err_t SR_SERVICE_HOST_TEST_ONLY handle_wake_locked(int64_t now_ms,
                                                              bool *wake_detected)
{
    if (wake_detected != NULL) {
        *wake_detected = false;
    }

    if (!s_sr.started || !s_sr.config.enable_wake_word || !s_sr.snapshot.active) {
        return ESP_OK;
    }
    if (s_sr.snapshot.last_wake_ms > 0 &&
        (now_ms - s_sr.snapshot.last_wake_ms) * 1000 < SR_SERVICE_WAKE_DEDUP_US) {
        return ESP_OK;
    }

    s_sr.snapshot.last_wake_ms = now_ms;
    s_sr.snapshot.last_error = ESP_OK;
    update_state_locked(SR_SERVICE_STATE_WAKE_DETECTED);
    if (wake_detected != NULL) {
        *wake_detected = true;
    }
    return ESP_OK;
}

#ifdef SR_SERVICE_ESP_SR_ENABLED
static void sr_backend_report_error(esp_err_t error)
{
    sr_lock();
    set_error_locked(error);
    s_sr.stop_requested = true;
    sr_unlock();
    emit_event(SR_SERVICE_EVENT_ERROR);
}

static esp_err_t sr_backend_init_locked(void)
{
    afe_config_t *afe_cfg;
    int feed_chunksize;
    int feed_channels;

    if (!s_sr.config.enable_wake_word) {
        return ESP_OK;
    }

    ESP_LOGI(TAG, "init ESP-SR partition=%s model=%s",
             s_sr.config.model_partition_label,
             s_sr.config.wakenet_model_name);

    s_sr.models = esp_srmodel_init(s_sr.config.model_partition_label);
    if (s_sr.models == NULL) {
        ESP_LOGE(TAG, "esp_srmodel_init failed partition=%s",
                 s_sr.config.model_partition_label);
        return ESP_FAIL;
    }

    if (s_sr.config.enable_wake_word &&
        esp_srmodel_exists(s_sr.models, (char *)s_sr.config.wakenet_model_name) < 0) {
        ESP_LOGE(TAG, "wakenet model not found: %s", s_sr.config.wakenet_model_name);
        return ESP_ERR_NOT_FOUND;
    }

    afe_cfg = afe_config_init(SR_SERVICE_AFE_INPUT_FORMAT,
                              s_sr.models,
                              AFE_TYPE_FD,
                              AFE_MODE_HIGH_PERF);
    if (afe_cfg == NULL) {
        ESP_LOGE(TAG, "afe_config_init failed");
        return ESP_FAIL;
    }

    afe_cfg->aec_init = true;
    afe_cfg->aec_mode = SR_SERVICE_AEC_MODE;
    afe_cfg->aec_filter_length = SR_SERVICE_AEC_FILTER_LENGTH;
    afe_cfg->aec_nlp_level = SR_SERVICE_AEC_NLP_LEVEL;
    afe_cfg->se_init = true;
    afe_cfg->ns_init = true;
    afe_cfg->wakenet_init = s_sr.config.enable_wake_word;
    afe_cfg->wakenet_model_name = s_sr.config.enable_wake_word ?
        (char *)s_sr.config.wakenet_model_name : NULL;
    afe_cfg->wakenet_mode = DET_MODE_2CH_90;
    afe_cfg->vad_init = false;
    afe_cfg->agc_init = false;
    afe_cfg->memory_alloc_mode = AFE_MEMORY_ALLOC_MORE_PSRAM;
    afe_cfg->fixed_output_channel = false;
    afe_cfg->output_playback_channel = false;
    afe_cfg = afe_config_check(afe_cfg);
    if (afe_cfg == NULL) {
        ESP_LOGE(TAG, "afe_config_check failed");
        return ESP_FAIL;
    }

    s_sr.afe_handle = esp_afe_handle_from_config(afe_cfg);
    if (s_sr.afe_handle == NULL) {
        free(afe_cfg);
        ESP_LOGE(TAG, "esp_afe_handle_from_config failed");
        return ESP_FAIL;
    }

    s_sr.afe_data = s_sr.afe_handle->create_from_config(afe_cfg);
    free(afe_cfg);
    if (s_sr.afe_data == NULL) {
        ESP_LOGE(TAG, "afe create failed");
        return ESP_FAIL;
    }

    feed_chunksize = s_sr.afe_handle->get_feed_chunksize(s_sr.afe_data);
    feed_channels = s_sr.afe_handle->get_feed_channel_num(s_sr.afe_data);
    if (feed_chunksize <= 0 || feed_channels <= 0) {
        ESP_LOGE(TAG, "invalid AFE feed shape chunk=%d channels=%d",
                 feed_chunksize,
                 feed_channels);
        return ESP_FAIL;
    }

    if ((uint32_t)feed_channels != SR_SERVICE_INPUT_CHANNEL_COUNT) {
        ESP_LOGE(TAG, "unexpected AFE feed channels=%d expected=%u",
                 feed_channels,
                 (unsigned)SR_SERVICE_INPUT_CHANNEL_COUNT);
        return ESP_FAIL;
    }

    s_sr.feed_bytes = (size_t)feed_chunksize * (size_t)feed_channels * sizeof(int16_t);
    s_sr.feed_buf = malloc(s_sr.feed_bytes);
    if (s_sr.feed_buf == NULL) {
        return ESP_ERR_NO_MEM;
    }

    ESP_LOGI(TAG,
             "ESP-SR AFE input=%s type=FD aec=%s filter=%d nlp=%s chunk=%d channels=%d bytes=%u",
             SR_SERVICE_AFE_INPUT_FORMAT,
             SR_SERVICE_AEC_MODE_NAME,
             SR_SERVICE_AEC_FILTER_LENGTH,
             SR_SERVICE_AEC_NLP_LEVEL_NAME,
             feed_chunksize,
             feed_channels,
             (unsigned)s_sr.feed_bytes);
    s_sr.afe_handle->print_pipeline(s_sr.afe_data);
    return ESP_OK;
}

static void sr_backend_deinit_locked(void)
{
    if (s_sr.afe_handle != NULL && s_sr.afe_data != NULL) {
        s_sr.afe_handle->destroy(s_sr.afe_data);
    }
    s_sr.afe_handle = NULL;
    s_sr.afe_data = NULL;

    if (s_sr.models != NULL) {
        esp_srmodel_deinit(s_sr.models);
    }
    s_sr.models = NULL;

    free(s_sr.feed_buf);
    s_sr.feed_buf = NULL;
    s_sr.feed_bytes = 0;
}

static bool sr_service_run_enabled(void)
{
    bool enabled;

    sr_lock();
    enabled = s_sr.run_enabled && s_sr.started && !s_sr.stop_requested;
    sr_unlock();
    return enabled;
}

static bool sr_wait_until_enabled(void)
{
    while (!s_sr.stop_requested) {
        if (sr_service_run_enabled()) {
            return true;
        }
        (void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    }
    return false;
}

static void sr_reset_afe_on_resume_if_needed(void)
{
    bool reset;

    sr_lock();
    reset = s_sr.reset_afe_on_resume;
    s_sr.reset_afe_on_resume = false;
    sr_unlock();

    if (reset && s_sr.afe_handle != NULL &&
        s_sr.afe_handle->reset_buffer != NULL &&
        s_sr.afe_data != NULL) {
        (void)s_sr.afe_handle->reset_buffer(s_sr.afe_data);
    }
}

static void sr_feed_task(void *arg)
{
    (void)arg;

    while (!s_sr.stop_requested) {
        if (!sr_wait_until_enabled()) {
            break;
        }

        int read_ret = audio_service_read_input(s_sr.input_token,
                                                s_sr.feed_buf,
                                                s_sr.feed_bytes,
                                                SR_SERVICE_READ_TIMEOUT_MS);
        if (read_ret < 0) {
            ESP_LOGW(TAG, "AudioService input read failed ret=%d", read_ret);
            sr_backend_report_error(ESP_FAIL);
            break;
        }
        if ((size_t)read_ret != s_sr.feed_bytes) {
            continue;
        }
        if (!sr_service_run_enabled()) {
            continue;
        }

        log_tdm_trace_if_needed(s_sr.feed_buf, s_sr.feed_bytes);

        int feed_ret = s_sr.afe_handle->feed(s_sr.afe_data, s_sr.feed_buf);
        if (feed_ret <= 0) {
            ESP_LOGW(TAG, "AFE feed failed ret=%d", feed_ret);
        }
    }

    s_sr.feed_task = NULL;
    vTaskDelete(NULL);
}

static void sr_detect_task(void *arg)
{
    (void)arg;

    while (!s_sr.stop_requested) {
        if (!sr_wait_until_enabled()) {
            break;
        }
        sr_reset_afe_on_resume_if_needed();

        afe_fetch_result_t *res = s_sr.afe_handle->fetch_with_delay != NULL ?
            s_sr.afe_handle->fetch_with_delay(s_sr.afe_data,
                                              pdMS_TO_TICKS(SR_SERVICE_FETCH_TIMEOUT_MS)) :
            s_sr.afe_handle->fetch(s_sr.afe_data);
        bool wake_detected = false;

        if (!sr_service_run_enabled()) {
            continue;
        }
        if (res == NULL) {
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
        if (res->ret_value != ESP_OK) {
            ESP_LOGW(TAG, "AFE fetch failed ret=%d", res->ret_value);
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }

        bool has_output_pcm = res->data != NULL && res->data_size > 0;

        sr_lock();
        if (s_sr.config.enable_wake_word && res->wakeup_state == WAKENET_DETECTED) {
            (void)handle_wake_locked(sr_now_ms(), &wake_detected);
        }
        if (has_output_pcm) {
            update_levels_locked(res->data, (size_t)res->data_size);
            stream_ring_write_locked(res->data, (size_t)res->data_size);
        }
        sr_unlock();

        if (has_output_pcm) {
            log_afe_trace_if_needed(res->data, (size_t)res->data_size);
        }

        if (sr_service_run_enabled() && wake_detected) {
            emit_event(SR_SERVICE_EVENT_WAKE_WORD);
        }
    }

    s_sr.detect_task = NULL;
    vTaskDelete(NULL);
}

static esp_err_t sr_backend_start_tasks_locked(void)
{
    if (!s_sr.config.enable_wake_word) {
        return ESP_OK;
    }

    s_sr.stop_requested = false;
    if (xTaskCreate(sr_feed_task,
                    "sr_feed",
                    SR_SERVICE_FEED_TASK_STACK_BYTES,
                    NULL,
                    SR_SERVICE_TASK_PRIORITY,
                    &s_sr.feed_task) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    if (xTaskCreate(sr_detect_task,
                    "sr_detect",
                    SR_SERVICE_DETECT_TASK_STACK_BYTES,
                    NULL,
                    SR_SERVICE_TASK_PRIORITY,
                    &s_sr.detect_task) != pdPASS) {
        s_sr.stop_requested = true;
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

static void sr_backend_wait_task_exit(TaskHandle_t *task)
{
    for (int i = 0; i < 50; ++i) {
        if (*task == NULL) {
            return;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

static void sr_notify_tasks(void)
{
    if (s_sr.feed_task != NULL) {
        xTaskNotifyGive(s_sr.feed_task);
    }
    if (s_sr.detect_task != NULL) {
        xTaskNotifyGive(s_sr.detect_task);
    }
}

static void sr_backend_request_stop_locked(void)
{
    s_sr.stop_requested = true;
    sr_notify_tasks();
}

static void sr_backend_wait_stopped(void)
{
    sr_backend_wait_task_exit(&s_sr.feed_task);
    sr_backend_wait_task_exit(&s_sr.detect_task);
}
#else
static esp_err_t sr_backend_init_locked(void)
{
    return ESP_OK;
}

static void sr_backend_deinit_locked(void)
{
}

static esp_err_t sr_backend_start_tasks_locked(void)
{
    return ESP_OK;
}

static void sr_backend_request_stop_locked(void)
{
}

static void sr_backend_wait_stopped(void)
{
}
#endif

void sr_service_config_init_defaults(sr_service_config_t *config)
{
    if (config == NULL) {
        return;
    }

    *config = (sr_service_config_t){
        .enable_wake_word = true,
        .start_active = true,
        .model_partition_label = SR_SERVICE_MODEL_PARTITION_LABEL,
        .wakenet_model_name = SR_SERVICE_WAKENET_MODEL_NAME,
    };
}

esp_err_t sr_service_start(const sr_service_config_t *config,
                           sr_service_event_cb_t cb,
                           void *cb_ctx)
{
    sr_service_config_t defaults;
    sr_service_config_t resolved;
    esp_err_t ret;

    if (config == NULL) {
        sr_service_config_init_defaults(&defaults);
        config = &defaults;
    }

    copy_text_config(&resolved, config);

    if (s_sr.lock == NULL) {
        s_sr.lock = xSemaphoreCreateMutex();
        if (s_sr.lock == NULL) {
            return ESP_ERR_NO_MEM;
        }
    }

    sr_lock();
    if (s_sr.started) {
        s_sr.event_cb = cb;
        s_sr.event_ctx = cb_ctx;
        sr_unlock();
        return ESP_OK;
    }

    memset(&s_sr.snapshot, 0, sizeof(s_sr.snapshot));
    s_sr.config = resolved;
    s_sr.event_cb = cb;
    s_sr.event_ctx = cb_ctx;
    s_sr.run_enabled = resolved.start_active;
    s_sr.snapshot.state = SR_SERVICE_STATE_INIT;
    s_sr.snapshot.wake_ready = resolved.enable_wake_word;
    s_sr.snapshot.active = resolved.start_active;
    s_sr.snapshot.last_error = ESP_OK;
    ret = alloc_buffers_locked();
    if (ret != ESP_OK) {
        set_error_locked(ret);
        sr_unlock();
        emit_event(SR_SERVICE_EVENT_ERROR);
        return ret;
    }
    ret = start_audio_input_if_needed_locked();
    if (ret != ESP_OK) {
        set_error_locked(ret);
        free_buffers();
        sr_unlock();
        emit_event(SR_SERVICE_EVENT_ERROR);
        return ret;
    }
    ret = sr_backend_init_locked();
    if (ret != ESP_OK) {
        set_error_locked(ret);
        sr_backend_deinit_locked();
        stop_audio_input_if_needed();
        free_buffers();
        sr_unlock();
        emit_event(SR_SERVICE_EVENT_ERROR);
        return ret;
    }
    ret = sr_backend_start_tasks_locked();
    if (ret != ESP_OK) {
        set_error_locked(ret);
        sr_backend_request_stop_locked();
        sr_unlock();
        sr_backend_wait_stopped();
        sr_lock();
        sr_backend_deinit_locked();
        stop_audio_input_if_needed();
        free_buffers();
        sr_unlock();
        emit_event(SR_SERVICE_EVENT_ERROR);
        return ret;
    }

    s_sr.started = true;
    update_state_locked(s_sr.run_enabled ? SR_SERVICE_STATE_LISTENING : SR_SERVICE_STATE_PAUSED);
#ifdef SR_SERVICE_ESP_SR_ENABLED
    if (s_sr.run_enabled) {
        sr_notify_tasks();
    }
#endif
    sr_unlock();

    ESP_LOGI(TAG,
             "SR service started wake=%d enabled=%d",
             resolved.enable_wake_word ? 1 : 0,
             resolved.start_active ? 1 : 0);
    return ESP_OK;
}

esp_err_t sr_service_stop(void)
{
    sr_lock();
    if (!s_sr.started) {
        sr_unlock();
        return ESP_OK;
    }
    sr_backend_request_stop_locked();
    sr_unlock();

    sr_backend_wait_stopped();

    sr_lock();
    sr_backend_deinit_locked();
    stop_audio_input_if_needed();
    free_buffers();
    memset(&s_sr.snapshot, 0, sizeof(s_sr.snapshot));
    s_sr.snapshot.state = SR_SERVICE_STATE_DISABLED;
    s_sr.snapshot.last_error = ESP_OK;
    s_sr.started = false;
    sr_unlock();

    ESP_LOGI(TAG, "SR service stopped");
    return ESP_OK;
}

esp_err_t sr_service_set_active(bool active)
{
    sr_lock();
    if (!s_sr.started) {
        sr_unlock();
        return ESP_ERR_INVALID_STATE;
    }

    s_sr.run_enabled = active;
    s_sr.snapshot.active = active;
    if (active) {
        s_sr.reset_afe_on_resume = true;
        update_state_locked(SR_SERVICE_STATE_LISTENING);
    } else {
        clear_runtime_state_locked();
        update_state_locked(SR_SERVICE_STATE_PAUSED);
    }
    sr_unlock();

#ifdef SR_SERVICE_ESP_SR_ENABLED
    sr_notify_tasks();
#endif
    return ESP_OK;
}

esp_err_t sr_service_stream_reset(void)
{
    sr_lock();
    stream_ring_reset_locked();
    sr_unlock();
    return ESP_OK;
}

esp_err_t sr_service_stream_read(void *dst, size_t dst_size, size_t *out_size)
{
    uint8_t *target = (uint8_t *)dst;
    size_t copied;
    size_t first;

    if (dst == NULL || dst_size == 0 || out_size == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    *out_size = 0;
    sr_lock();
    if (s_sr.stream_ring == NULL || s_sr.stream_capacity == 0 || s_sr.stream_size == 0) {
        sr_unlock();
        return ESP_OK;
    }

    copied = s_sr.stream_size < dst_size ? s_sr.stream_size : dst_size;
    first = s_sr.stream_capacity - s_sr.stream_read;
    if (first > copied) {
        first = copied;
    }
    memcpy(target, s_sr.stream_ring + s_sr.stream_read, first);
    if (copied > first) {
        memcpy(target + first, s_sr.stream_ring, copied - first);
    }
    s_sr.stream_read = (s_sr.stream_read + copied) % s_sr.stream_capacity;
    s_sr.stream_size -= copied;
    *out_size = copied;
    sr_unlock();
    return ESP_OK;
}

sr_service_snapshot_t sr_service_get_snapshot(void)
{
    sr_service_snapshot_t snap;

    sr_lock();
    snap = s_sr.snapshot;
    sr_unlock();
    return snap;
}

#ifdef SR_SERVICE_HOST_TEST
void sr_service_test_reset(void)
{
    stop_audio_input_if_needed();
    free_buffers();
    memset(&s_sr, 0, sizeof(s_sr));
}

esp_err_t sr_service_test_feed_wake(void)
{
    bool wake_detected = false;
    esp_err_t ret;

    sr_lock();
    ret = handle_wake_locked(sr_now_ms(), &wake_detected);
    sr_unlock();

    if (ret == ESP_OK && wake_detected) {
        emit_event(SR_SERVICE_EVENT_WAKE_WORD);
    }
    return ret;
}
#endif
