#include "sr_service.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>

#include "audio_service.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#ifdef SR_SERVICE_ESP_SR_ENABLED
#include "esp_afe_config.h"
#include "esp_afe_sr_iface.h"
#include "esp_afe_sr_models.h"
#include "esp_wn_iface.h"
#include "model_path.h"
#endif

#define SR_SERVICE_FEED_TASK_STACK_BYTES   4096U
#define SR_SERVICE_DETECT_TASK_STACK_BYTES 4096U
#define SR_SERVICE_TASK_PRIORITY           5U
#define SR_SERVICE_TASK_YIELD_MS           10U
#define SR_SERVICE_READ_TIMEOUT_MS         100U
#define SR_SERVICE_FETCH_TIMEOUT_MS        2000U
#ifndef SR_SERVICE_MIC_GAIN_DB
#define SR_SERVICE_MIC_GAIN_DB             16.0f
#endif
#define SR_SERVICE_RINGBUF_DROP_LOG_MS     1000U
#define SR_SERVICE_TX_AUDIO_LOG_MS         500
#define SR_SERVICE_TX_AUDIO_LOG_BYTES      16000U
#define SR_SERVICE_TDM_TRACE_INTERVAL_MS   250
#define SR_SERVICE_AFE_TRACE_INTERVAL_MS   250

#ifdef SR_SERVICE_ESP_SR_ENABLED
#define SR_SERVICE_AEC_MODE AEC_MODE_FD_HIGH_PERF
#define SR_SERVICE_AEC_MODE_NAME "FD_HIGH_PERF"
#define SR_SERVICE_AEC_FILTER_LENGTH 4
#define SR_SERVICE_AEC_NLP_LEVEL AEC_NLP_LEVEL_VERYAGGR
#define SR_SERVICE_AEC_NLP_LEVEL_NAME "VERYAGGR"
#define SR_SERVICE_STRINGIFY_VALUE(x) #x
#define SR_SERVICE_STRINGIFY(x) SR_SERVICE_STRINGIFY_VALUE(x)
#ifndef TEST_SR_VAD_MODE
#define TEST_SR_VAD_MODE VAD_MODE_0
#endif
#define SR_SERVICE_VAD_MODE TEST_SR_VAD_MODE
#define SR_SERVICE_VAD_MODE_NAME SR_SERVICE_STRINGIFY(SR_SERVICE_VAD_MODE)
#define SR_SERVICE_VAD_MIN_SPEECH_MS 100
#define SR_SERVICE_VAD_MIN_NOISE_MS 800
#define SR_SERVICE_PRE_ROLL_MS 200U
#define SR_SERVICE_PCM_BYTES_PER_MS 32U
#define SR_SERVICE_PRE_ROLL_BYTES (SR_SERVICE_PRE_ROLL_MS * SR_SERVICE_PCM_BYTES_PER_MS)
#define SR_SERVICE_VOICE_END_MS 500U
#define SR_SERVICE_VAD_RMS_ATTACK_NUM 35U
#define SR_SERVICE_VAD_RMS_RELEASE_NUM 8U
#define SR_SERVICE_VAD_RMS_ALPHA_DEN 100U
#define SR_SERVICE_RMS_GATE_EMA_WINDOW_MS 400U
#define SR_SERVICE_RMS_GATE_EMA_ALPHA_NUM 8U
#define SR_SERVICE_RMS_GATE_EMA_ALPHA_DEN 100U
#define SR_SERVICE_RMS_GATE_EMA_SCALE 256U
#define SR_SERVICE_RMS_GATE_INPUT_CAP 32U
#define SR_SERVICE_RMS_GATE_THRESHOLD 8U
#define SR_SERVICE_RMS_GATE_START_MS 200U
#define SR_SERVICE_VAD_GATE_LOG_MS 500
#if CONFIG_SR_VADN_VADNET1_MEDIUM
#define SR_SERVICE_VAD_BACKEND_NAME "VADNET1_MEDIUM"
#else
#define SR_SERVICE_VAD_BACKEND_NAME "WEBRTC"
#endif
#endif

static const char *TAG = "sr_service";
static float s_sr_mic_gain_db = SR_SERVICE_MIC_GAIN_DB;

typedef enum {
    SR_RUN_STOPPED = 0,
    SR_RUN_PAUSED,
    SR_RUN_RUNNING,
    SR_RUN_ERROR,
} sr_run_state_t;

typedef struct {
    uint64_t sums[SR_SERVICE_INPUT_CHANNEL_COUNT];
    uint32_t peaks[SR_SERVICE_INPUT_CHANNEL_COUNT];
    size_t frames;
} sr_tdm_metrics_t;

typedef struct {
    sr_service_config_t config;
    sr_service_event_cb_t event_cb;
    void *event_ctx;
    SemaphoreHandle_t lock;

    esp_err_t last_error;
    int64_t last_wake_ms;
    uint32_t rms;
    int16_t peak;

    int64_t last_ringbuf_drop_log_ms;
    size_t ringbuf_dropped_bytes;
    int64_t last_tx_audio_log_ms;
    size_t tx_audio_bytes;
    size_t tx_audio_last_log_bytes;
    uint32_t tx_audio_frames;

    int64_t last_tdm_log_ms;
    int64_t last_afe_log_ms;
    int64_t last_vad_gate_log_ms;
    uint32_t vad_rms_ema;
    uint32_t rms_gate_ema_q8;
    bool wake_latched;
    bool voice_activity_enabled;
    bool audio_publish_enabled;
    bool voice_activity_active;
    int64_t rms_gate_candidate_ms;
    int64_t voice_last_ms;
    sr_run_state_t run_state;
    bool reset_afe_pending;
    audio_input_token_t input_token;

#ifdef SR_SERVICE_ESP_SR_ENABLED
    srmodel_list_t *models;
    const esp_afe_sr_iface_t *afe_handle;
    esp_afe_sr_data_t *afe_data;
    TaskHandle_t feed_task;
    TaskHandle_t detect_task;
    int16_t *feed_buf;
    size_t feed_bytes;
    uint8_t *pre_roll_buf;
    size_t pre_roll_len;
    uint8_t *pending_vad_cache;
    size_t pending_vad_cache_len;
    volatile bool stop_requested;
#endif
} sr_service_ctx_t;

typedef struct {
    bool wake;
    bool voice_start;
    bool voice_end;
} sr_detect_events_t;

typedef struct {
    sr_detect_events_t events;
    bool data_valid;
    bool vad_speech;
    bool rms_gate;
} sr_voice_result_t;

static sr_service_ctx_t s_sr;

static int64_t sr_now_ms(void);
static void sr_lock(void);
static void sr_unlock(void);
static void sr_enter_paused_locked(void);
static void sr_enter_running_locked(void);
static bool sr_record_wake_locked(int64_t now_ms);
static void sr_reset_wake_locked(void);
static void sr_reset_voice_locked(void);
static void sr_enter_error_locked(esp_err_t error);
static sr_service_snapshot_t sr_snapshot_build_locked(void);
#ifdef SR_SERVICE_ESP_SR_ENABLED
static bool sr_handle_wakeup_locked(const afe_fetch_result_t *res);
static sr_detect_events_t sr_detect_locked(const afe_fetch_result_t *res);
static sr_voice_result_t sr_detect_voice_locked(const afe_fetch_result_t *res);
static void sr_publish_audio_locked(const afe_fetch_result_t *res, const sr_voice_result_t *voice);
static void sr_update_vad_rms_ema_locked(bool vad_speech);
static void sr_update_rms_gate_ema_locked(void);
static void sr_pending_vad_cache_store_locked(const afe_fetch_result_t *res);
static void sr_pre_roll_append_locked(const void *pcm, size_t bytes);
static void sr_publish_prefix_locked(void);
static void sr_emit_detect_events(const sr_detect_events_t *events);
static void sr_log_vad_gate_locked(bool vad_speech, bool upload);
#endif
static void sr_audio_tx_reset_locked(void);
static void sr_stream_reset_locked(void);
static void sr_stream_write_locked(const void *pcm, size_t bytes);
static void sr_note_tx_audio_locked(size_t bytes);
static void emit_event(sr_service_event_t event);
static void free_buffers(void);
static void copy_text_config(sr_service_config_t *dst, const sr_service_config_t *src);
static esp_err_t alloc_buffers_locked(void);
static esp_err_t sr_start_input_locked(void);
static void sr_stop_input(void);
static void update_levels_locked(const void *pcm, size_t bytes);
static void sr_log_tdm_trace(const void *pcm, size_t bytes);
static void sr_log_afe_trace(const void *pcm, size_t bytes);
static esp_err_t sr_backend_init_locked(void);
static void sr_backend_deinit_locked(void);
static esp_err_t sr_backend_start_tasks_locked(void);
static void sr_backend_request_stop_locked(void);
static void sr_backend_wait_stopped(void);

#ifdef SR_SERVICE_ESP_SR_ENABLED
static void sr_notify_tasks(void);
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
    if (s_sr.run_state != SR_RUN_STOPPED) {
        s_sr.event_cb = cb;
        s_sr.event_ctx = cb_ctx;
        sr_unlock();
        return ESP_OK;
    }

    s_sr.config = resolved;
    s_sr.event_cb = cb;
    s_sr.event_ctx = cb_ctx;
    s_sr.last_error = ESP_OK;
    s_sr.last_wake_ms = 0;
    s_sr.rms = 0;
    s_sr.peak = 0;
    if (resolved.start_active) {
        sr_enter_running_locked();
    } else {
        sr_enter_paused_locked();
    }
    ret = alloc_buffers_locked();
    if (ret != ESP_OK) {
        sr_enter_error_locked(ret);
        sr_unlock();
        emit_event(SR_SERVICE_EVENT_ERROR);
        return ret;
    }
    ret = sr_start_input_locked();
    if (ret != ESP_OK) {
        sr_enter_error_locked(ret);
        free_buffers();
        sr_unlock();
        emit_event(SR_SERVICE_EVENT_ERROR);
        return ret;
    }
    ret = sr_backend_init_locked();
    if (ret != ESP_OK) {
        sr_enter_error_locked(ret);
        sr_backend_deinit_locked();
        sr_stop_input();
        free_buffers();
        sr_unlock();
        emit_event(SR_SERVICE_EVENT_ERROR);
        return ret;
    }
    ret = sr_backend_start_tasks_locked();
    if (ret != ESP_OK) {
        sr_enter_error_locked(ret);
        sr_backend_request_stop_locked();
        sr_unlock();
        sr_backend_wait_stopped();
        sr_lock();
        sr_backend_deinit_locked();
        sr_stop_input();
        free_buffers();
        sr_unlock();
        emit_event(SR_SERVICE_EVENT_ERROR);
        return ret;
    }

#ifdef SR_SERVICE_ESP_SR_ENABLED
    if (s_sr.run_state == SR_RUN_RUNNING) {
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
    if (s_sr.run_state == SR_RUN_STOPPED) {
        sr_unlock();
        return ESP_OK;
    }
    sr_backend_request_stop_locked();
    sr_unlock();

    sr_backend_wait_stopped();

    sr_lock();
    sr_backend_deinit_locked();
    sr_stop_input();
    free_buffers();
    s_sr.last_error = ESP_OK;
    s_sr.last_wake_ms = 0;
    s_sr.rms = 0;
    s_sr.peak = 0;
    s_sr.run_state = SR_RUN_STOPPED;
    sr_unlock();

    ESP_LOGI(TAG, "SR service stopped");
    return ESP_OK;
}

esp_err_t sr_service_set_active(bool active)
{
    sr_lock();
    if (s_sr.run_state == SR_RUN_STOPPED) {
        sr_unlock();
        return ESP_ERR_INVALID_STATE;
    }

    if (active) {
        sr_enter_running_locked();
    } else {
        sr_enter_paused_locked();
    }
    sr_unlock();

#ifdef SR_SERVICE_ESP_SR_ENABLED
    sr_notify_tasks();
#endif
    return ESP_OK;
}

esp_err_t sr_service_set_audio_publish_enabled(bool enabled)
{
    sr_lock();
    if (s_sr.run_state == SR_RUN_STOPPED ||
        s_sr.run_state == SR_RUN_ERROR) {
        sr_unlock();
        return ESP_ERR_INVALID_STATE;
    }

    if (s_sr.audio_publish_enabled != enabled) {
        s_sr.audio_publish_enabled = enabled;
        s_sr.ringbuf_dropped_bytes = 0;
        s_sr.last_tx_audio_log_ms = 0;
        s_sr.tx_audio_bytes = 0;
        s_sr.tx_audio_last_log_bytes = 0;
        s_sr.tx_audio_frames = 0;
    }
    sr_unlock();

#ifdef SR_SERVICE_ESP_SR_ENABLED
    sr_notify_tasks();
#endif
    return ESP_OK;
}

esp_err_t sr_service_set_voice_activity_enabled(bool enabled)
{
    sr_lock();
    if (s_sr.run_state == SR_RUN_STOPPED ||
        s_sr.run_state == SR_RUN_ERROR) {
        sr_unlock();
        return ESP_ERR_INVALID_STATE;
    }

    if (s_sr.voice_activity_enabled != enabled) {
        s_sr.voice_activity_enabled = enabled;
        if (!enabled) {
            s_sr.audio_publish_enabled = false;
            sr_reset_voice_locked();
        }
        s_sr.last_vad_gate_log_ms = 0;
        s_sr.vad_rms_ema = 0;
        s_sr.rms_gate_ema_q8 = 0;
        s_sr.pending_vad_cache_len = 0;
    }
    sr_unlock();

#ifdef SR_SERVICE_ESP_SR_ENABLED
    sr_notify_tasks();
#endif
    return ESP_OK;
}

esp_err_t sr_service_publish_voice_prefix(void)
{
#ifdef SR_SERVICE_ESP_SR_ENABLED
    sr_lock();
    if (s_sr.run_state == SR_RUN_STOPPED ||
        s_sr.run_state == SR_RUN_ERROR) {
        sr_unlock();
        return ESP_ERR_INVALID_STATE;
    }
    sr_publish_prefix_locked();
    sr_unlock();
    return ESP_OK;
#else
    return ESP_OK;
#endif
}

esp_err_t sr_service_clear_audio_tx(void)
{
    sr_lock();
    if (s_sr.run_state == SR_RUN_STOPPED ||
        s_sr.run_state == SR_RUN_ERROR) {
        sr_unlock();
        return ESP_ERR_INVALID_STATE;
    }
    sr_audio_tx_reset_locked();
    sr_unlock();
    return ESP_OK;
}

esp_err_t sr_service_reset_wake(void)
{
    sr_lock();
    if (s_sr.run_state == SR_RUN_STOPPED ||
        s_sr.run_state == SR_RUN_ERROR) {
        sr_unlock();
        return ESP_ERR_INVALID_STATE;
    }
    sr_reset_wake_locked();
    sr_unlock();
    return ESP_OK;
}

sr_service_snapshot_t sr_service_get_snapshot(void)
{
    sr_service_snapshot_t snap;

    sr_lock();
    snap = sr_snapshot_build_locked();
    sr_unlock();
    return snap;
}

#if defined(SR_SERVICE_HOST_TEST) || TEST_SR_TTS_ECHO_UPLOAD_ENABLED || TEST_WS1_SMOKE_ENABLED || TEST_APP_KEY_INTERRUPT_SMOKE_ENABLED
#ifdef SR_SERVICE_HOST_TEST
void sr_service_test_reset(void)
{
    sr_stop_input();
    free_buffers();
    memset(&s_sr, 0, sizeof(s_sr));
}
#endif

esp_err_t sr_service_test_feed_wake(void)
{
    bool wake_emitted = false;
    esp_err_t ret;

    sr_lock();
    wake_emitted = sr_record_wake_locked(sr_now_ms());
    ret = ESP_OK;
    sr_unlock();

    if (wake_emitted) {
        emit_event(SR_SERVICE_EVENT_WAKE_WORD);
    }
    return ret;
}
#endif

#ifdef TEST_SR_WAKE_SMOKE_ENABLED
void sr_service_test_set_mic_gain_db(float gain_db)
{
    s_sr_mic_gain_db = gain_db;
}
#endif

static void sr_enter_paused_locked(void)
{
    s_sr.run_state = SR_RUN_PAUSED;
    sr_reset_wake_locked();
}

static void sr_enter_running_locked(void)
{
    s_sr.run_state = SR_RUN_RUNNING;
    s_sr.reset_afe_pending = true;
    s_sr.last_error = ESP_OK;
    sr_reset_wake_locked();
}

static bool sr_record_wake_locked(int64_t now_ms)
{
    if (s_sr.run_state != SR_RUN_RUNNING || !s_sr.config.enable_wake_word || s_sr.wake_latched) {
        return false;
    }
    if (s_sr.last_wake_ms > 0 &&
        (now_ms - s_sr.last_wake_ms) * 1000 < SR_SERVICE_WAKE_DEDUP_US) {
        return false;
    }

    s_sr.last_wake_ms = now_ms;
    s_sr.last_error = ESP_OK;
    s_sr.wake_latched = true;
    return true;
}

static void sr_reset_wake_locked(void)
{
    s_sr.wake_latched = false;
    s_sr.voice_activity_enabled = false;
    s_sr.audio_publish_enabled = false;
    s_sr.last_vad_gate_log_ms = 0;
    s_sr.vad_rms_ema = 0;
    s_sr.rms_gate_ema_q8 = 0;
    s_sr.pre_roll_len = 0;
    s_sr.pending_vad_cache_len = 0;
    sr_reset_voice_locked();
    sr_stream_reset_locked();
}

static void sr_reset_voice_locked(void)
{
    s_sr.voice_activity_active = false;
    s_sr.rms_gate_candidate_ms = 0;
    s_sr.voice_last_ms = 0;
}

static void sr_enter_error_locked(esp_err_t error)
{
    s_sr.last_error = error == ESP_OK ? ESP_FAIL : error;
    s_sr.run_state = SR_RUN_ERROR;
}

static sr_service_state_t sr_snapshot_state_from_run_state(sr_run_state_t state)
{
    switch (state) {
    case SR_RUN_STOPPED:
        return SR_SERVICE_STATE_DISABLED;
    case SR_RUN_PAUSED:
        return SR_SERVICE_STATE_PAUSED;
    case SR_RUN_RUNNING:
        return SR_SERVICE_STATE_RUNNING;
    case SR_RUN_ERROR:
        return SR_SERVICE_STATE_ERROR;
    default:
        return SR_SERVICE_STATE_ERROR;
    }
}

static sr_service_snapshot_t sr_snapshot_build_locked(void)
{
    return (sr_service_snapshot_t){
        .state = sr_snapshot_state_from_run_state(s_sr.run_state),
        .wake_ready = s_sr.config.enable_wake_word && s_sr.run_state == SR_RUN_RUNNING,
        .active = (s_sr.run_state == SR_RUN_RUNNING),
        .wake_latched = s_sr.wake_latched,
        .voice_activity_enabled = s_sr.voice_activity_enabled,
        .audio_publish_enabled = s_sr.audio_publish_enabled,
        .voice_activity_active = s_sr.voice_activity_active,
        .last_error = s_sr.last_error,
        .last_wake_ms = s_sr.last_wake_ms,
        .rms = s_sr.rms,
        .peak = s_sr.peak,
    };
}

#ifdef SR_SERVICE_ESP_SR_ENABLED
static bool sr_handle_wakeup_locked(const afe_fetch_result_t *res)
{
    if (!s_sr.config.enable_wake_word || res->wakeup_state != WAKENET_DETECTED) {
        return false;
    }
    return sr_record_wake_locked(sr_now_ms());
}

static sr_detect_events_t sr_detect_locked(const afe_fetch_result_t *res)
{
    sr_detect_events_t events = {0};
    events.wake = sr_handle_wakeup_locked(res);
    if (!s_sr.wake_latched) {
        return events;
    }
    if (!s_sr.voice_activity_enabled) {
        sr_reset_voice_locked();
        return events;
    }

    sr_voice_result_t voice = sr_detect_voice_locked(res);
    events.voice_start = voice.events.voice_start;
    events.voice_end = voice.events.voice_end;
    sr_publish_audio_locked(res, &voice);
    return events;
}

static sr_voice_result_t sr_detect_voice_locked(const afe_fetch_result_t *res)
{
    sr_voice_result_t voice = {0};

    if (res->data == NULL || res->data_size <= 0) {
        return voice;
    }

    voice.data_valid = true;
    update_levels_locked(res->data, (size_t)res->data_size);

    voice.vad_speech = res->vad_state == VAD_SPEECH;
    sr_update_vad_rms_ema_locked(voice.vad_speech);
    sr_update_rms_gate_ema_locked();
    voice.rms_gate = s_sr.rms_gate_ema_q8 >=
        SR_SERVICE_RMS_GATE_THRESHOLD * SR_SERVICE_RMS_GATE_EMA_SCALE;

    bool voice_qualified = voice.vad_speech || voice.rms_gate;
    int64_t now_ms = sr_now_ms();

    if (voice_qualified) {
        s_sr.voice_last_ms = now_ms;
        if (voice.rms_gate && s_sr.rms_gate_candidate_ms == 0) {
            s_sr.rms_gate_candidate_ms = now_ms;
        }
    } else if (!s_sr.voice_activity_active) {
        s_sr.rms_gate_candidate_ms = 0;
    }

    bool rms_gate_ready = voice.rms_gate &&
        s_sr.rms_gate_candidate_ms > 0 &&
        (uint32_t)(now_ms - s_sr.rms_gate_candidate_ms) >= SR_SERVICE_RMS_GATE_START_MS;
    bool voice_started = !s_sr.voice_activity_active &&
        (voice.vad_speech || rms_gate_ready);
    if (voice_started) {
        s_sr.voice_activity_active = true;
        if (res->vad_cache != NULL && res->vad_cache_size > 0) {
            sr_pending_vad_cache_store_locked(res);
        }
        voice.events.voice_start = true;
        ESP_LOGI(TAG,
                 "SR_VOICE start source=%s vad=%d rms=%u rms_ema=%u rms_gate_ema=%u",
                 voice.vad_speech ? "vad" : "rms_ema",
                 voice.vad_speech ? 1 : 0,
                 (unsigned)s_sr.rms,
                 (unsigned)s_sr.vad_rms_ema,
                 (unsigned)(s_sr.rms_gate_ema_q8 / SR_SERVICE_RMS_GATE_EMA_SCALE));
    }

    bool voice_ended = !voice_qualified &&
        s_sr.voice_activity_active &&
        s_sr.voice_last_ms > 0 &&
        (uint32_t)(now_ms - s_sr.voice_last_ms) >= SR_SERVICE_VOICE_END_MS;
    if (voice_ended) {
        sr_reset_voice_locked();
        s_sr.pending_vad_cache_len = 0;
        voice.events.voice_end = true;
        ESP_LOGI(TAG,
                 "SR_VOICE end rms_ema=%u rms_gate_ema=%u",
                 (unsigned)s_sr.vad_rms_ema,
                 (unsigned)(s_sr.rms_gate_ema_q8 / SR_SERVICE_RMS_GATE_EMA_SCALE));
    }

    return voice;
}

static void sr_publish_audio_locked(const afe_fetch_result_t *res, const sr_voice_result_t *voice)
{
    if (voice == NULL || !voice->data_valid) {
        return;
    }

    bool should_publish = s_sr.wake_latched && s_sr.audio_publish_enabled;
    if (should_publish) {
        sr_stream_write_locked(res->data, (size_t)res->data_size);
    }
    sr_log_vad_gate_locked(voice->vad_speech, should_publish);
    sr_pre_roll_append_locked(res->data, (size_t)res->data_size);
}
#endif

static void sr_audio_tx_reset_locked(void)
{
    if (s_sr.config.audio_tx_ringbuf != NULL) {
        (void)rb_reset(s_sr.config.audio_tx_ringbuf);
    }
    s_sr.ringbuf_dropped_bytes = 0;
    s_sr.last_tx_audio_log_ms = 0;
    s_sr.tx_audio_bytes = 0;
    s_sr.tx_audio_last_log_bytes = 0;
    s_sr.tx_audio_frames = 0;
}

static void sr_stream_reset_locked(void)
{
    sr_audio_tx_reset_locked();
    s_sr.last_vad_gate_log_ms = 0;
    s_sr.vad_rms_ema = 0;
    s_sr.rms_gate_ema_q8 = 0;
    sr_reset_voice_locked();
    s_sr.pre_roll_len = 0;
    s_sr.pending_vad_cache_len = 0;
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

static void sr_stream_write_locked(const void *pcm, size_t bytes)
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
        return;
    }
    sr_note_tx_audio_locked(bytes);
}

static void sr_note_tx_audio_locked(size_t bytes)
{
    int64_t now_ms = sr_now_ms();
    s_sr.tx_audio_bytes += bytes;
    s_sr.tx_audio_frames++;

    size_t delta_bytes = s_sr.tx_audio_bytes - s_sr.tx_audio_last_log_bytes;
    if (s_sr.last_tx_audio_log_ms == 0 ||
        now_ms - s_sr.last_tx_audio_log_ms >= SR_SERVICE_TX_AUDIO_LOG_MS ||
        delta_bytes >= SR_SERVICE_TX_AUDIO_LOG_BYTES) {
        ESP_LOGI(TAG,
                 "SR_TX_AUDIO total_bytes=%u delta_bytes=%u frames=%u rms=%u peak=%d",
                 (unsigned)s_sr.tx_audio_bytes,
                 (unsigned)delta_bytes,
                 (unsigned)s_sr.tx_audio_frames,
                 (unsigned)s_sr.rms,
                 (int)s_sr.peak);
        s_sr.last_tx_audio_log_ms = now_ms;
        s_sr.tx_audio_last_log_bytes = s_sr.tx_audio_bytes;
    }
}

#ifdef SR_SERVICE_ESP_SR_ENABLED
static void sr_update_vad_rms_ema_locked(bool vad_speech)
{
    uint32_t alpha = vad_speech ? SR_SERVICE_VAD_RMS_ATTACK_NUM : SR_SERVICE_VAD_RMS_RELEASE_NUM;
    uint32_t rms = s_sr.rms;

    if (s_sr.vad_rms_ema == 0) {
        s_sr.vad_rms_ema = rms;
        return;
    }

    s_sr.vad_rms_ema = (uint32_t)(((uint64_t)s_sr.vad_rms_ema *
                                        (SR_SERVICE_VAD_RMS_ALPHA_DEN - alpha) +
                                    (uint64_t)rms * alpha +
                                   (SR_SERVICE_VAD_RMS_ALPHA_DEN / 2U)) /
                                   SR_SERVICE_VAD_RMS_ALPHA_DEN);
}

static void sr_update_rms_gate_ema_locked(void)
{
    uint32_t rms = s_sr.rms > SR_SERVICE_RMS_GATE_INPUT_CAP ?
        SR_SERVICE_RMS_GATE_INPUT_CAP : s_sr.rms;

    s_sr.rms_gate_ema_q8 = (uint32_t)(((uint64_t)s_sr.rms_gate_ema_q8 *
                                           (SR_SERVICE_RMS_GATE_EMA_ALPHA_DEN -
                                            SR_SERVICE_RMS_GATE_EMA_ALPHA_NUM) +
                                       (uint64_t)rms *
                                           SR_SERVICE_RMS_GATE_EMA_SCALE *
                                           SR_SERVICE_RMS_GATE_EMA_ALPHA_NUM +
                                       (SR_SERVICE_RMS_GATE_EMA_ALPHA_DEN / 2U)) /
                                      SR_SERVICE_RMS_GATE_EMA_ALPHA_DEN);
}

static void sr_pending_vad_cache_store_locked(const afe_fetch_result_t *res)
{
    if (res == NULL || res->vad_cache == NULL || res->vad_cache_size <= 0 ||
        s_sr.pending_vad_cache == NULL) {
        return;
    }

    size_t bytes = (size_t)res->vad_cache_size;
    if (bytes > SR_SERVICE_PRE_ROLL_BYTES) {
        bytes = SR_SERVICE_PRE_ROLL_BYTES;
    }
    memcpy(s_sr.pending_vad_cache, res->vad_cache, bytes);
    s_sr.pending_vad_cache_len = bytes;
}

static void sr_pre_roll_append_locked(const void *pcm, size_t bytes)
{
    if (s_sr.pre_roll_buf == NULL || pcm == NULL || bytes == 0) {
        return;
    }

    if (bytes >= SR_SERVICE_PRE_ROLL_BYTES) {
        memcpy(s_sr.pre_roll_buf,
               (const uint8_t *)pcm + bytes - SR_SERVICE_PRE_ROLL_BYTES,
               SR_SERVICE_PRE_ROLL_BYTES);
        s_sr.pre_roll_len = SR_SERVICE_PRE_ROLL_BYTES;
        return;
    }

    if (s_sr.pre_roll_len + bytes > SR_SERVICE_PRE_ROLL_BYTES) {
        size_t drop = s_sr.pre_roll_len + bytes - SR_SERVICE_PRE_ROLL_BYTES;
        memmove(s_sr.pre_roll_buf, s_sr.pre_roll_buf + drop, s_sr.pre_roll_len - drop);
        s_sr.pre_roll_len -= drop;
    }

    memcpy(s_sr.pre_roll_buf + s_sr.pre_roll_len, pcm, bytes);
    s_sr.pre_roll_len += bytes;
}

static void sr_publish_prefix_locked(void)
{
    size_t remaining = SR_SERVICE_PRE_ROLL_BYTES;
    if (s_sr.pending_vad_cache != NULL && s_sr.pending_vad_cache_len > 0) {
        size_t cache_bytes = s_sr.pending_vad_cache_len;
        if (cache_bytes > remaining) {
            cache_bytes = remaining;
        }
        ESP_LOGI(TAG, "SR_VAD_CACHE bytes=%u", (unsigned)cache_bytes);
        sr_stream_write_locked(s_sr.pending_vad_cache, cache_bytes);
        remaining -= cache_bytes;
        s_sr.pending_vad_cache_len = 0;
    }

    if (remaining > 0 && s_sr.pre_roll_buf != NULL && s_sr.pre_roll_len > 0) {
        size_t pre_roll_bytes = s_sr.pre_roll_len > remaining ? remaining : s_sr.pre_roll_len;
        const uint8_t *start = s_sr.pre_roll_buf + s_sr.pre_roll_len - pre_roll_bytes;
        ESP_LOGI(TAG, "SR_PRE_ROLL bytes=%u", (unsigned)pre_roll_bytes);
        sr_stream_write_locked(start, pre_roll_bytes);
    }
}

static void sr_emit_detect_events(const sr_detect_events_t *events)
{
    if (events == NULL) {
        return;
    }
    if (events->wake) {
        emit_event(SR_SERVICE_EVENT_WAKE_WORD);
    }
    if (events->voice_start) {
        emit_event(SR_SERVICE_EVENT_VOICE_ACTIVITY_START);
    }
    if (events->voice_end) {
        emit_event(SR_SERVICE_EVENT_VOICE_ACTIVITY_END);
    }
}

static void sr_log_vad_gate_locked(bool vad_speech, bool upload)
{
    int64_t now_ms = sr_now_ms();

    if (s_sr.last_vad_gate_log_ms != 0 &&
        now_ms - s_sr.last_vad_gate_log_ms < SR_SERVICE_VAD_GATE_LOG_MS) {
        return;
    }

    ESP_LOGI(TAG,
             "SR_VAD_GATE vad=%d upload=%d rms=%u rms_ema=%u rms_gate_ema=%u",
             vad_speech ? 1 : 0,
             upload ? 1 : 0,
             (unsigned)s_sr.rms,
             (unsigned)s_sr.vad_rms_ema,
             (unsigned)(s_sr.rms_gate_ema_q8 / SR_SERVICE_RMS_GATE_EMA_SCALE));
    s_sr.last_vad_gate_log_ms = now_ms;
}

static void sr_backend_report_error(esp_err_t error)
{
    sr_lock();
    sr_enter_error_locked(error);
    s_sr.stop_requested = true;
    sr_unlock();
    emit_event(SR_SERVICE_EVENT_ERROR);
}

static esp_err_t sr_backend_init_locked(void)
{
    afe_config_t *afe_cfg;
    char *vad_model_name = NULL;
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

#if CONFIG_SR_VADN_VADNET1_MEDIUM
    vad_model_name = esp_srmodel_filter(s_sr.models, ESP_VADN_PREFIX, NULL);
    if (vad_model_name == NULL) {
        ESP_LOGE(TAG, "vadnet model not found");
        return ESP_ERR_NOT_FOUND;
    }
#endif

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
    afe_cfg->vad_init = true;
    afe_cfg->vad_mode = SR_SERVICE_VAD_MODE;
    afe_cfg->vad_model_name = vad_model_name;
    afe_cfg->vad_min_speech_ms = SR_SERVICE_VAD_MIN_SPEECH_MS;
    afe_cfg->vad_min_noise_ms = SR_SERVICE_VAD_MIN_NOISE_MS;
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
    s_sr.pre_roll_buf = malloc(SR_SERVICE_PRE_ROLL_BYTES);
    s_sr.pending_vad_cache = malloc(SR_SERVICE_PRE_ROLL_BYTES);
    if (s_sr.pre_roll_buf == NULL || s_sr.pending_vad_cache == NULL) {
        return ESP_ERR_NO_MEM;
    }

    ESP_LOGI(TAG,
             "ESP-SR AFE input=%s type=FD aec=%s filter=%d nlp=%s vad=%s speech_ms=%d noise_ms=%d chunk=%d channels=%d bytes=%u",
             SR_SERVICE_AFE_INPUT_FORMAT,
             SR_SERVICE_AEC_MODE_NAME,
             SR_SERVICE_AEC_FILTER_LENGTH,
             SR_SERVICE_AEC_NLP_LEVEL_NAME,
             SR_SERVICE_VAD_BACKEND_NAME "/" SR_SERVICE_VAD_MODE_NAME,
             SR_SERVICE_VAD_MIN_SPEECH_MS,
             SR_SERVICE_VAD_MIN_NOISE_MS,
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
    free(s_sr.pre_roll_buf);
    s_sr.pre_roll_buf = NULL;
    s_sr.pre_roll_len = 0;
    free(s_sr.pending_vad_cache);
    s_sr.pending_vad_cache = NULL;
    s_sr.pending_vad_cache_len = 0;
}

static bool sr_service_enabled(void)
{
    bool enabled;

    sr_lock();
    enabled = (s_sr.run_state == SR_RUN_RUNNING) &&
        !s_sr.stop_requested;
    sr_unlock();
    return enabled;
}

static bool sr_wait_until_enabled(void)
{
    while (!s_sr.stop_requested) {
        if (sr_service_enabled()) {
            return true;
        }
        (void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    }
    return false;
}

static void sr_reset_afe(void)
{
    bool reset;

    sr_lock();
    reset = s_sr.reset_afe_pending;
    s_sr.reset_afe_pending = false;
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
        if (!sr_service_enabled()) {
            continue;
        }

        sr_log_tdm_trace(s_sr.feed_buf, s_sr.feed_bytes);

        int feed_ret = s_sr.afe_handle->feed(s_sr.afe_data, s_sr.feed_buf);
        if (feed_ret <= 0) {
            ESP_LOGW(TAG, "AFE feed failed ret=%d", feed_ret);
        }
        vTaskDelay(pdMS_TO_TICKS(SR_SERVICE_TASK_YIELD_MS));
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
        sr_reset_afe();

        afe_fetch_result_t *res = s_sr.afe_handle->fetch_with_delay != NULL ?
            s_sr.afe_handle->fetch_with_delay(s_sr.afe_data,
                                              pdMS_TO_TICKS(SR_SERVICE_FETCH_TIMEOUT_MS)) :
            s_sr.afe_handle->fetch(s_sr.afe_data);
        sr_detect_events_t events;
        bool has_output_pcm;

        if (!sr_service_enabled()) {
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
        has_output_pcm = res->data != NULL && res->data_size > 0;

        sr_lock();
        events = sr_detect_locked(res);
        sr_unlock();

        if (has_output_pcm) {
            sr_log_afe_trace(res->data, (size_t)res->data_size);
        }

        sr_emit_detect_events(&events);
        vTaskDelay(pdMS_TO_TICKS(SR_SERVICE_TASK_YIELD_MS));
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

static int64_t sr_now_ms(void)
{
    return esp_timer_get_time() / 1000;
}

static void sr_lock(void)
{
    if (s_sr.lock != NULL) {
        xSemaphoreTake(s_sr.lock, portMAX_DELAY);
    }
}

static void sr_unlock(void)
{
    if (s_sr.lock != NULL) {
        xSemaphoreGive(s_sr.lock);
    }
}

static void emit_event(sr_service_event_t event)
{
    sr_service_event_cb_t cb = s_sr.event_cb;
    void *ctx = s_sr.event_ctx;

    if (cb != NULL) {
        cb(event, ctx);
    }
}

static void free_buffers(void)
{
    sr_stream_reset_locked();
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

static void copy_text_config(sr_service_config_t *dst, const sr_service_config_t *src)
{
    *dst = *src;
    if (dst->model_partition_label == NULL) {
        dst->model_partition_label = SR_SERVICE_MODEL_PARTITION_LABEL;
    }
    if (dst->wakenet_model_name == NULL) {
        dst->wakenet_model_name = SR_SERVICE_WAKENET_MODEL_NAME;
    }
}

static esp_err_t alloc_buffers_locked(void)
{
    free_buffers();
    return ESP_OK;
}

static esp_err_t sr_start_input_locked(void)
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

static void sr_stop_input(void)
{
    if (s_sr.config.enable_wake_word && s_sr.input_token != AUDIO_SERVICE_TOKEN_NONE) {
        (void)audio_service_stop_input(&s_sr.input_token);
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

static void update_levels_locked(const void *pcm, size_t bytes)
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

static void sr_log_tdm_trace(const void *pcm, size_t bytes)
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

static void sr_log_afe_trace(const void *pcm, size_t bytes)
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
