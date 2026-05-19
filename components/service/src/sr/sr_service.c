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

static const char *TAG = "sr_service";

#ifndef SR_SERVICE_ESP_SR_ENABLED
#define SR_SERVICE_ESP_SR_ONLY __attribute__((unused))
#else
#define SR_SERVICE_ESP_SR_ONLY
#endif

#ifndef SR_SERVICE_HOST_TEST
#define SR_SERVICE_HOST_TEST_ONLY __attribute__((unused))
#else
#define SR_SERVICE_HOST_TEST_ONLY
#endif

#define SR_SERVICE_FEED_TASK_STACK_BYTES   4096U
#define SR_SERVICE_DETECT_TASK_STACK_BYTES 4096U
#define SR_SERVICE_TASK_PRIORITY           5U
#define SR_SERVICE_READ_TIMEOUT_MS         100U
#define SR_SERVICE_AFE_VAD_MIN_SPEECH_MS   256
#define SR_SERVICE_AFE_VAD_MIN_NOISE_MS    800
#define SR_SERVICE_AFE_VAD_DELAY_MS        256
#define SR_SERVICE_MIC_GAIN_DB             27.0f

typedef struct {
    sr_service_config_t config;
    sr_service_snapshot_t snapshot;
    sr_service_event_cb_t event_cb;
    void *event_ctx;
    SemaphoreHandle_t lock;

    uint8_t *pre_roll;
    size_t pre_roll_capacity;
    size_t pre_roll_size;
    size_t pre_roll_write;

    uint8_t *turn;
    size_t turn_capacity;
    size_t turn_size;

    ai_service_state_t ai_state;
    int64_t guard_until_ms;
    int64_t wake_suppress_until_ms;
    uint32_t wake_suppress_silence_ms;
    uint32_t speech_ms;
    uint32_t silence_ms;
    uint32_t interrupt_ms;
    int64_t last_vad_log_ms;
    bool wake_suppress_wait_silence;
    bool playback_active;
    bool started;
    audio_input_token_t input_token;

#ifdef SR_SERVICE_ESP_SR_ENABLED
    srmodel_list_t *models;
    const esp_afe_sr_iface_t *afe_handle;
    esp_afe_sr_data_t *afe_data;
    TaskHandle_t feed_task;
    TaskHandle_t detect_task;
    int16_t *feed_buf;
    size_t feed_bytes;
    volatile bool stop_requested;
#endif
} sr_service_ctx_t;

static sr_service_ctx_t s_sr;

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

static uint32_t resolve_u32(uint32_t value, uint32_t fallback)
{
    return value == 0 ? fallback : value;
}

static size_t bytes_per_ms(void)
{
    return (SR_SERVICE_SAMPLE_RATE_HZ *
            SR_SERVICE_CHANNEL_COUNT *
            (SR_SERVICE_BITS_PER_SAMPLE / 8U)) / 1000U;
}

static uint32_t bytes_to_ms(size_t bytes)
{
    size_t per_ms = bytes_per_ms();
    return per_ms == 0 ? 0 : (uint32_t)(bytes / per_ms);
}

static size_t ms_to_bytes(uint32_t ms)
{
    return (size_t)ms * bytes_per_ms();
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

static void update_state_locked(sr_service_state_t state)
{
    s_sr.snapshot.state = state;
}

static void refresh_guard_locked(int64_t now_ms)
{
    if (!s_sr.snapshot.playback_guard) {
        return;
    }
    if (s_sr.ai_state == AI_SERVICE_STATE_SPEAKING) {
        return;
    }
    if (s_sr.playback_active) {
        return;
    }
    if (s_sr.guard_until_ms > 0 && now_ms < s_sr.guard_until_ms) {
        return;
    }

    s_sr.snapshot.playback_guard = false;
    s_sr.guard_until_ms = 0;
    if (!s_sr.snapshot.paused && !s_sr.snapshot.speech_active) {
        update_state_locked(SR_SERVICE_STATE_LISTENING);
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

static void set_error_locked(esp_err_t error)
{
    s_sr.snapshot.last_error = error == ESP_OK ? ESP_FAIL : error;
    update_state_locked(SR_SERVICE_STATE_ERROR);
}

static void free_buffers(void)
{
    free(s_sr.pre_roll);
    free(s_sr.turn);
    s_sr.pre_roll = NULL;
    s_sr.turn = NULL;
    s_sr.pre_roll_capacity = 0;
    s_sr.pre_roll_size = 0;
    s_sr.pre_roll_write = 0;
    s_sr.turn_capacity = 0;
    s_sr.turn_size = 0;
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

    if (!s_sr.config.enable_vad) {
        return ESP_OK;
    }

    s_sr.pre_roll_capacity = ms_to_bytes(s_sr.config.pre_roll_ms);
    s_sr.turn_capacity = s_sr.config.max_bytes;
    if (s_sr.pre_roll_capacity == 0 || s_sr.turn_capacity == 0) {
        return ESP_ERR_INVALID_ARG;
    }

    s_sr.pre_roll = calloc(1, s_sr.pre_roll_capacity);
    s_sr.turn = calloc(1, s_sr.turn_capacity);
    if (s_sr.pre_roll == NULL || s_sr.turn == NULL) {
        free_buffers();
        return ESP_ERR_NO_MEM;
    }

    return ESP_OK;
}

static esp_err_t start_audio_input_if_needed_locked(void)
{
    if (!s_sr.config.enable_wake_word && !s_sr.config.enable_vad) {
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
        .mic_gain_db = SR_SERVICE_MIC_GAIN_DB,
    };

    return audio_service_start_input(&input, &s_sr.input_token);
}

static void stop_audio_input_if_needed(void)
{
    if ((s_sr.config.enable_wake_word || s_sr.config.enable_vad) &&
        s_sr.input_token != AUDIO_SERVICE_TOKEN_NONE) {
        (void)audio_service_stop_input(&s_sr.input_token);
    }
}

static void update_levels_locked(const void *pcm, size_t bytes)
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

static void write_pre_roll_locked(const void *pcm, size_t bytes)
{
    const uint8_t *src = (const uint8_t *)pcm;

    if (s_sr.pre_roll == NULL || s_sr.pre_roll_capacity == 0 ||
        pcm == NULL || bytes == 0) {
        return;
    }

    /* pre-roll 是环形缓存，只保存最近一小段音频，给 VAD 起点补头。 */
    for (size_t i = 0; i < bytes; ++i) {
        s_sr.pre_roll[s_sr.pre_roll_write] = src[i];
        s_sr.pre_roll_write = (s_sr.pre_roll_write + 1) % s_sr.pre_roll_capacity;
        if (s_sr.pre_roll_size < s_sr.pre_roll_capacity) {
            ++s_sr.pre_roll_size;
        }
    }
}

static size_t copy_pre_roll_locked(uint8_t *dst, size_t dst_size)
{
    size_t start;

    if (dst == NULL || dst_size == 0 || s_sr.pre_roll == NULL ||
        s_sr.pre_roll_size == 0) {
        return 0;
    }

    if (s_sr.pre_roll_size < s_sr.pre_roll_capacity) {
        start = 0;
    } else {
        start = s_sr.pre_roll_write;
    }

    size_t copied = s_sr.pre_roll_size < dst_size ? s_sr.pre_roll_size : dst_size;
    for (size_t i = 0; i < copied; ++i) {
        dst[i] = s_sr.pre_roll[(start + i) % s_sr.pre_roll_capacity];
    }
    return copied;
}

static esp_err_t append_turn_locked(const void *pcm, size_t bytes)
{
    if (pcm == NULL || bytes == 0) {
        return ESP_OK;
    }
    if (s_sr.turn == NULL || s_sr.turn_capacity == 0) {
        return ESP_ERR_INVALID_STATE;
    }
    if (bytes > s_sr.turn_capacity - s_sr.turn_size) {
        s_sr.turn_size = s_sr.turn_capacity;
        s_sr.snapshot.current_bytes = s_sr.turn_size;
        s_sr.snapshot.current_duration_ms = bytes_to_ms(s_sr.turn_size);
        return ESP_ERR_INVALID_SIZE;
    }

    memcpy(s_sr.turn + s_sr.turn_size, pcm, bytes);
    s_sr.turn_size += bytes;
    s_sr.snapshot.current_bytes = s_sr.turn_size;
    s_sr.snapshot.current_duration_ms = bytes_to_ms(s_sr.turn_size);
    return ESP_OK;
}

static esp_err_t begin_turn_locked(int64_t now_ms)
{
    if (s_sr.turn == NULL || s_sr.turn_capacity == 0) {
        return ESP_ERR_INVALID_STATE;
    }

    /* 新 turn 从 pre-roll 开始，避免 VAD 判定窗口吃掉用户句首。 */
    s_sr.turn_size = copy_pre_roll_locked(s_sr.turn, s_sr.turn_capacity);
    s_sr.snapshot.current_bytes = s_sr.turn_size;
    s_sr.snapshot.current_duration_ms = bytes_to_ms(s_sr.turn_size);
    s_sr.snapshot.speech_active = true;
    s_sr.snapshot.last_speech_start_ms = now_ms;
    s_sr.snapshot.last_error = ESP_OK;
    s_sr.silence_ms = 0;
    update_state_locked(SR_SERVICE_STATE_SPEECH_ACTIVE);
    return ESP_OK;
}

static void end_turn_locked(int64_t now_ms)
{
    s_sr.snapshot.speech_active = false;
    s_sr.snapshot.last_speech_end_ms = now_ms;
    s_sr.speech_ms = 0;
    s_sr.silence_ms = 0;
    s_sr.interrupt_ms = 0;
    if (s_sr.snapshot.playback_guard) {
        update_state_locked(SR_SERVICE_STATE_PLAYBACK_GUARD);
    } else {
        update_state_locked(SR_SERVICE_STATE_LISTENING);
    }
}

static esp_err_t SR_SERVICE_HOST_TEST_ONLY handle_wake_locked(int64_t now_ms,
                                                              sr_service_event_t *event)
{
    if (event != NULL) {
        *event = SR_SERVICE_EVENT_ERROR;
    }

    if (!s_sr.started || !s_sr.config.enable_wake_word || s_sr.snapshot.paused) {
        return ESP_OK;
    }
    refresh_guard_locked(now_ms);
    if (s_sr.snapshot.playback_guard) {
        return ESP_OK;
    }
    if (s_sr.snapshot.last_wake_ms > 0 &&
        (now_ms - s_sr.snapshot.last_wake_ms) * 1000 < SR_SERVICE_WAKE_DEDUP_US) {
        return ESP_OK;
    }

    s_sr.snapshot.last_wake_ms = now_ms;
    s_sr.wake_suppress_until_ms = now_ms + (int64_t)SR_SERVICE_WAKE_SUPPRESS_MS;
    s_sr.wake_suppress_silence_ms = 0;
    s_sr.wake_suppress_wait_silence = true;
    s_sr.snapshot.last_error = ESP_OK;
    update_state_locked(SR_SERVICE_STATE_WAKE_DETECTED);
    if (event != NULL) {
        *event = SR_SERVICE_EVENT_WAKE_WORD;
    }
    return ESP_OK;
}

static bool should_use_interrupt_path_locked(void)
{
    /*
     * 现阶段先关闭播放中抢话路径：实测 wake greeting/TTS 播放会被官方 VAD
     * 报成 speech，若在 guard 内触发 interrupt，会把 AIService 带入 cancel/error。
     * 后续确认 AEC/ref 稳定后，再单独打开 barge-in 策略。
     */
    return false;
}

static bool should_accept_vad_turn_locked(void)
{
    return s_sr.ai_state == AI_SERVICE_STATE_LISTENING ||
           should_use_interrupt_path_locked();
}

static esp_err_t finish_on_limits_locked(int64_t now_ms, sr_service_event_t *event)
{
    if (!s_sr.snapshot.speech_active) {
        return ESP_OK;
    }

    if (s_sr.snapshot.current_duration_ms >= s_sr.config.max_record_ms ||
        s_sr.snapshot.current_bytes >= s_sr.config.max_bytes) {
        end_turn_locked(now_ms);
        if (event != NULL) {
            *event = SR_SERVICE_EVENT_TIMEOUT;
        }
    }
    return ESP_OK;
}

static esp_err_t SR_SERVICE_HOST_TEST_ONLY process_vad_locked(bool speech,
                                                              const void *pcm,
                                                              size_t bytes,
                                                              uint32_t frame_ms,
                                                              sr_service_event_t *event);

static void log_vad_trace_locked(bool speech, uint32_t frame_ms, const char *stage)
{
    int64_t now_ms = sr_now_ms();

    if (!should_accept_vad_turn_locked() && !s_sr.snapshot.speech_active) {
        return;
    }
    if (!speech && !s_sr.snapshot.speech_active &&
        now_ms - s_sr.last_vad_log_ms < 1000) {
        return;
    }
    if (speech || s_sr.snapshot.speech_active ||
        now_ms - s_sr.last_vad_log_ms >= 1000) {
        s_sr.last_vad_log_ms = now_ms;
        ESP_LOGI(TAG,
                 "vad trace stage=%s speech=%d frame_ms=%u rms=%lu peak=%d speech_ms=%u silence_ms=%u active=%d ai=%d guard=%d",
                 stage,
                 speech ? 1 : 0,
                 (unsigned)frame_ms,
                 (unsigned long)s_sr.snapshot.rms,
                 (int)s_sr.snapshot.peak,
                 (unsigned)s_sr.speech_ms,
                 (unsigned)s_sr.silence_ms,
                 s_sr.snapshot.speech_active ? 1 : 0,
                 (int)s_sr.ai_state,
                 s_sr.snapshot.playback_guard ? 1 : 0);
    }
}

static void SR_SERVICE_ESP_SR_ONLY process_detect_event(sr_service_event_t event)
{
    if (event != SR_SERVICE_EVENT_ERROR) {
        emit_event(event);
    }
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

    if (!s_sr.config.enable_wake_word && !s_sr.config.enable_vad) {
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
    afe_cfg->aec_mode = AEC_MODE_FD_LOW_COST;
    afe_cfg->aec_filter_length = 4;
    afe_cfg->aec_nlp_level = AEC_NLP_LEVEL_AGGR;
    afe_cfg->se_init = true;
    afe_cfg->ns_init = true;
    afe_cfg->wakenet_init = s_sr.config.enable_wake_word;
    afe_cfg->wakenet_model_name = s_sr.config.enable_wake_word ?
        (char *)s_sr.config.wakenet_model_name : NULL;
    afe_cfg->wakenet_mode = DET_MODE_2CH_90;
    afe_cfg->vad_init = s_sr.config.enable_vad;
    /*
     * VAD 的主要去抖交给 ESP-SR。SRService 只保留很薄的状态确认层，
     * 避免键盘声/短噪声直接触发上传，同时用 pre-roll 补回句首。
     */
    afe_cfg->vad_mode = VAD_MODE_2;
    afe_cfg->vad_min_speech_ms = SR_SERVICE_AFE_VAD_MIN_SPEECH_MS;
    afe_cfg->vad_min_noise_ms = SR_SERVICE_AFE_VAD_MIN_NOISE_MS;
    afe_cfg->vad_delay_ms = SR_SERVICE_AFE_VAD_DELAY_MS;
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
             "ESP-SR AFE input=%s type=FD aec=FD_LOW_COST chunk=%d channels=%d bytes=%u",
             SR_SERVICE_AFE_INPUT_FORMAT,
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

static void sr_feed_task(void *arg)
{
    (void)arg;

    while (!s_sr.stop_requested) {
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
        afe_fetch_result_t *res = s_sr.afe_handle->fetch(s_sr.afe_data);
        sr_service_event_t wake_event = SR_SERVICE_EVENT_ERROR;
        sr_service_event_t vad_event = SR_SERVICE_EVENT_ERROR;
        uint32_t frame_ms = 0;

        if (res == NULL) {
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
        if (res->ret_value != ESP_OK) {
            ESP_LOGW(TAG, "AFE fetch failed ret=%d", res->ret_value);
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }

        sr_lock();
        if (s_sr.config.enable_wake_word && res->wakeup_state == WAKENET_DETECTED) {
            (void)handle_wake_locked(sr_now_ms(), &wake_event);
        }
        if (s_sr.config.enable_vad && res->data != NULL && res->data_size > 0) {
            frame_ms = bytes_to_ms((size_t)res->data_size);
            if (frame_ms == 0) {
                frame_ms = 10;
            }
            (void)process_vad_locked(res->vad_state == VAD_SPEECH,
                                     res->data,
                                     (size_t)res->data_size,
                                     frame_ms,
                                     &vad_event);
        }
        sr_unlock();

        process_detect_event(wake_event);
        process_detect_event(vad_event);
    }

    s_sr.detect_task = NULL;
    vTaskDelete(NULL);
}

static esp_err_t sr_backend_start_tasks_locked(void)
{
    if (!s_sr.config.enable_wake_word && !s_sr.config.enable_vad) {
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

static void sr_backend_request_stop_locked(void)
{
    s_sr.stop_requested = true;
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

static esp_err_t SR_SERVICE_HOST_TEST_ONLY process_vad_locked(bool speech,
                                                              const void *pcm,
                                                              size_t bytes,
                                                              uint32_t frame_ms,
                                                              sr_service_event_t *event)
{
    int64_t now_ms = sr_now_ms();
    bool was_active;
    esp_err_t ret;

    if (event != NULL) {
        *event = SR_SERVICE_EVENT_ERROR;
    }
    if (!s_sr.started || !s_sr.config.enable_vad || s_sr.snapshot.paused) {
        return ESP_OK;
    }

    refresh_guard_locked(now_ms);
    update_levels_locked(pcm, bytes);
    if (s_sr.wake_suppress_wait_silence) {
        bool suppress_timeout = s_sr.wake_suppress_until_ms > 0 &&
                                now_ms >= s_sr.wake_suppress_until_ms;
        if (speech) {
            s_sr.wake_suppress_silence_ms = 0;
        } else {
            s_sr.wake_suppress_silence_ms += frame_ms;
        }
        /* WakeNet 命中后丢弃唤醒词尾音，直到静音或最大保护窗口结束。 */
        s_sr.speech_ms = 0;
        s_sr.silence_ms = 0;
        s_sr.interrupt_ms = 0;
        s_sr.turn_size = 0;
        s_sr.snapshot.speech_active = false;
        s_sr.snapshot.current_bytes = 0;
        s_sr.snapshot.current_duration_ms = 0;
        if (!suppress_timeout &&
            s_sr.wake_suppress_silence_ms < s_sr.config.silence_end_window_ms) {
            return ESP_OK;
        }
        s_sr.wake_suppress_wait_silence = false;
        s_sr.wake_suppress_until_ms = 0;
        s_sr.wake_suppress_silence_ms = 0;
        return ESP_OK;
    }
    if (s_sr.wake_suppress_until_ms > 0 && now_ms < s_sr.wake_suppress_until_ms) {
        /* WakeNet 命中后先丢掉唤醒词尾音，避免“你好小智”被提交成第一轮 turn。 */
        s_sr.speech_ms = 0;
        s_sr.silence_ms = 0;
        s_sr.interrupt_ms = 0;
        s_sr.turn_size = 0;
        s_sr.snapshot.speech_active = false;
        s_sr.snapshot.current_bytes = 0;
        s_sr.snapshot.current_duration_ms = 0;
        return ESP_OK;
    }
    if (!should_accept_vad_turn_locked()) {
        /* AI 未激活时 VAD 只更新音量快照，不生成 turn，避免误提交背景声音。 */
        s_sr.speech_ms = 0;
        s_sr.silence_ms = 0;
        s_sr.interrupt_ms = 0;
        s_sr.turn_size = 0;
        s_sr.snapshot.speech_active = false;
        s_sr.snapshot.current_bytes = 0;
        s_sr.snapshot.current_duration_ms = 0;
        return ESP_OK;
    }
    write_pre_roll_locked(pcm, bytes);
    log_vad_trace_locked(speech, frame_ms, "raw");

    was_active = s_sr.snapshot.speech_active;
    if (speech && !was_active &&
        s_sr.config.speech_start_min_rms > 0 &&
        s_sr.snapshot.rms < s_sr.config.speech_start_min_rms) {
        /* VAD 偶尔会把键盘等瞬态噪声判成人声；起始阶段先用 RMS 做轻量门限。 */
        speech = false;
        log_vad_trace_locked(speech, frame_ms, "rms_gate");
    }

    if (speech) {
        s_sr.silence_ms = 0;

        if (should_use_interrupt_path_locked() && !was_active) {
            s_sr.interrupt_ms += frame_ms;
            if (s_sr.interrupt_ms >= s_sr.config.interrupt_confirm_ms) {
                ret = begin_turn_locked(now_ms);
                if (ret != ESP_OK) {
                    set_error_locked(ret);
                    return ret;
                }
                if (event != NULL) {
                    *event = SR_SERVICE_EVENT_INTERRUPT;
                }
            }
            return finish_on_limits_locked(now_ms, event);
        }

        s_sr.speech_ms += frame_ms;
        if (!was_active && s_sr.speech_ms >= s_sr.config.speech_start_window_ms) {
            ret = begin_turn_locked(now_ms);
            if (ret != ESP_OK) {
                set_error_locked(ret);
                return ret;
            }
            if (event != NULL) {
                *event = SR_SERVICE_EVENT_SPEECH_START;
            }
            return finish_on_limits_locked(now_ms, event);
        }
    } else {
        s_sr.speech_ms = 0;
        s_sr.interrupt_ms = 0;
        if (was_active) {
            s_sr.silence_ms += frame_ms;
            if (s_sr.silence_ms >= s_sr.config.silence_end_window_ms) {
                end_turn_locked(now_ms);
                if (event != NULL) {
                    *event = SR_SERVICE_EVENT_SPEECH_END;
                }
                return ESP_OK;
            }
        }
    }

    if (was_active && s_sr.snapshot.speech_active) {
        ret = append_turn_locked(pcm, bytes);
        if (ret != ESP_OK) {
            end_turn_locked(now_ms);
            if (event != NULL) {
                *event = SR_SERVICE_EVENT_TIMEOUT;
            }
            return ESP_OK;
        }
    }

    return finish_on_limits_locked(now_ms, event);
}

void sr_service_config_init_defaults(sr_service_config_t *config)
{
    if (config == NULL) {
        return;
    }

    *config = (sr_service_config_t){
        .enable_wake_word = true,
        .enable_vad = true,
        .model_partition_label = SR_SERVICE_MODEL_PARTITION_LABEL,
        .wakenet_model_name = SR_SERVICE_WAKENET_MODEL_NAME,
        .speech_start_window_ms = SR_SERVICE_SPEECH_START_WINDOW_MS,
        .silence_end_window_ms = SR_SERVICE_SILENCE_END_WINDOW_MS,
        .interrupt_confirm_ms = SR_SERVICE_INTERRUPT_CONFIRM_MS,
        .speech_start_min_rms = SR_SERVICE_SPEECH_START_MIN_RMS,
        .max_record_ms = SR_SERVICE_MAX_RECORD_MS,
        .max_bytes = SR_SERVICE_MAX_AUDIO_BYTES,
        .pre_roll_ms = SR_SERVICE_PRE_ROLL_MS,
        .playback_ignore_ms = SR_SERVICE_PLAYBACK_IGNORE_MS,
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
    resolved.speech_start_window_ms =
        resolve_u32(resolved.speech_start_window_ms, SR_SERVICE_SPEECH_START_WINDOW_MS);
    resolved.silence_end_window_ms =
        resolve_u32(resolved.silence_end_window_ms, SR_SERVICE_SILENCE_END_WINDOW_MS);
    resolved.interrupt_confirm_ms =
        resolve_u32(resolved.interrupt_confirm_ms, SR_SERVICE_INTERRUPT_CONFIRM_MS);
    resolved.speech_start_min_rms =
        resolve_u32(resolved.speech_start_min_rms, SR_SERVICE_SPEECH_START_MIN_RMS);
    resolved.max_record_ms = resolve_u32(resolved.max_record_ms, SR_SERVICE_MAX_RECORD_MS);
    resolved.max_bytes = resolve_u32(resolved.max_bytes, SR_SERVICE_MAX_AUDIO_BYTES);
    resolved.pre_roll_ms = resolve_u32(resolved.pre_roll_ms, SR_SERVICE_PRE_ROLL_MS);
    resolved.playback_ignore_ms =
        resolve_u32(resolved.playback_ignore_ms, SR_SERVICE_PLAYBACK_IGNORE_MS);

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
    s_sr.ai_state = AI_SERVICE_STATE_IDLE;
    s_sr.snapshot.state = SR_SERVICE_STATE_INIT;
    s_sr.snapshot.wake_ready = resolved.enable_wake_word;
    s_sr.snapshot.vad_ready = resolved.enable_vad;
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
    update_state_locked(SR_SERVICE_STATE_LISTENING);
    sr_unlock();

    ESP_LOGI(TAG, "SR service started wake=%d vad=%d", resolved.enable_wake_word, resolved.enable_vad);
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

esp_err_t sr_service_pause(void)
{
    sr_lock();
    if (!s_sr.started) {
        sr_unlock();
        return ESP_ERR_INVALID_STATE;
    }

    s_sr.snapshot.paused = true;
    s_sr.snapshot.speech_active = false;
    update_state_locked(SR_SERVICE_STATE_PAUSED);
    sr_unlock();
    return ESP_OK;
}

esp_err_t sr_service_resume(void)
{
    sr_lock();
    if (!s_sr.started) {
        sr_unlock();
        return ESP_ERR_INVALID_STATE;
    }

    s_sr.snapshot.paused = false;
    update_state_locked(s_sr.snapshot.playback_guard ?
        SR_SERVICE_STATE_PLAYBACK_GUARD : SR_SERVICE_STATE_LISTENING);
    sr_unlock();
    return ESP_OK;
}

esp_err_t sr_service_set_ai_state(ai_service_state_t state)
{
    int64_t now_ms = sr_now_ms();

    sr_lock();
    s_sr.ai_state = state;
    if (state == AI_SERVICE_STATE_SPEAKING) {
        s_sr.playback_active = true;
        s_sr.snapshot.playback_guard = true;
        s_sr.guard_until_ms = 0;
        if (!s_sr.snapshot.paused && !s_sr.snapshot.speech_active) {
            update_state_locked(SR_SERVICE_STATE_PLAYBACK_GUARD);
        }
    } else if (state == AI_SERVICE_STATE_IDLE ||
               state == AI_SERVICE_STATE_LISTENING ||
               state == AI_SERVICE_STATE_ERROR) {
        s_sr.playback_active = false;
        if (state == AI_SERVICE_STATE_LISTENING) {
            /* 进入可对话状态后清掉唤醒尾音抑制，避免 hello 播放结束后继续挡住首轮 VAD。 */
            s_sr.wake_suppress_until_ms = 0;
            s_sr.wake_suppress_silence_ms = 0;
            s_sr.wake_suppress_wait_silence = false;
        }
        if (s_sr.guard_until_ms <= 0 || now_ms >= s_sr.guard_until_ms) {
            s_sr.snapshot.playback_guard = false;
            s_sr.guard_until_ms = 0;
        }
        if (!s_sr.snapshot.paused && !s_sr.snapshot.speech_active && s_sr.started) {
            update_state_locked(s_sr.snapshot.playback_guard ?
                SR_SERVICE_STATE_PLAYBACK_GUARD : SR_SERVICE_STATE_LISTENING);
        }
    }
    sr_unlock();
    return ESP_OK;
}

esp_err_t sr_service_set_playback_active(bool active)
{
    int64_t now_ms = sr_now_ms();

    sr_lock();
    if (active) {
        s_sr.playback_active = true;
        s_sr.snapshot.playback_guard = true;
        s_sr.guard_until_ms = 0;
        if (!s_sr.snapshot.paused && !s_sr.snapshot.speech_active) {
            update_state_locked(SR_SERVICE_STATE_PLAYBACK_GUARD);
        }
    } else {
        s_sr.playback_active = false;
        s_sr.guard_until_ms = now_ms + (int64_t)s_sr.config.playback_ignore_ms;
        refresh_guard_locked(now_ms);
    }
    sr_unlock();
    return ESP_OK;
}

esp_err_t sr_service_take_turn_audio(uint8_t **data,
                                     size_t *size,
                                     uint32_t *duration_ms)
{
    uint8_t *copy;

    if (data == NULL || size == NULL || duration_ms == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    *data = NULL;
    *size = 0;
    *duration_ms = 0;

    sr_lock();
    if (s_sr.turn_size == 0 || s_sr.turn == NULL) {
        sr_unlock();
        return ESP_ERR_INVALID_STATE;
    }

    copy = malloc(s_sr.turn_size);
    if (copy == NULL) {
        sr_unlock();
        return ESP_ERR_NO_MEM;
    }

    memcpy(copy, s_sr.turn, s_sr.turn_size);
    *data = copy;
    *size = s_sr.turn_size;
    *duration_ms = s_sr.snapshot.current_duration_ms;

    s_sr.turn_size = 0;
    s_sr.snapshot.current_bytes = 0;
    s_sr.snapshot.current_duration_ms = 0;
    sr_unlock();
    return ESP_OK;
}

void sr_service_release_turn_audio(uint8_t *data)
{
    free(data);
}

sr_service_snapshot_t sr_service_get_snapshot(void)
{
    sr_service_snapshot_t snap;
    int64_t now_ms = sr_now_ms();

    sr_lock();
    refresh_guard_locked(now_ms);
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
    sr_service_event_t event = SR_SERVICE_EVENT_ERROR;
    esp_err_t ret;

    sr_lock();
    ret = handle_wake_locked(sr_now_ms(), &event);
    sr_unlock();

    if (ret == ESP_OK && event == SR_SERVICE_EVENT_WAKE_WORD) {
        emit_event(event);
    }
    return ret;
}

esp_err_t sr_service_test_feed_vad(bool speech,
                                   const void *pcm,
                                   size_t bytes,
                                   uint32_t frame_ms)
{
    sr_service_event_t event = SR_SERVICE_EVENT_ERROR;
    esp_err_t ret;

    sr_lock();
    ret = process_vad_locked(speech, pcm, bytes, frame_ms, &event);
    sr_unlock();

    if (ret == ESP_OK && event != SR_SERVICE_EVENT_ERROR) {
        emit_event(event);
    } else if (ret != ESP_OK) {
        emit_event(SR_SERVICE_EVENT_ERROR);
    }
    return ret;
}
#endif
