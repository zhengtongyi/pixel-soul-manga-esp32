#include "ai_service_worker.h"

#ifdef AI_SERVICE_TEST_HOOKS
#include "ai_service_test.h"
#endif

#include "audio_service.h"
#include "esp_log.h"
#include "network_service.h"

#include <stdio.h>
#include <string.h>

#ifndef AI_SERVICE_OUTPUT_GAIN_DB
#define AI_SERVICE_OUTPUT_GAIN_DB 0
#endif

#define AI_SERVICE_PLAYBACK_WRITE_TIMEOUT_MS 5000U
#define AI_SERVICE_PLAYBACK_WRITE_SLICE_BYTES 4096U

static const char *TAG = "ai_service_worker";
static audio_output_token_t s_playback_token = AUDIO_SERVICE_TOKEN_NONE;
#ifdef AI_SERVICE_TEST_HOOKS
static ai_service_test_playback_stats_t s_test_playback;
#endif

static esp_err_t consume_pending_control(void);
static esp_err_t handle_cancel(void);
static void handle_sr_speech_start(void);
static esp_err_t handle_sr_speech_end(sr_service_event_t event);
static void handle_end_with_reason(const char *reason);
static void handle_worker_disabled(void);
static void handle_sr_event(sr_service_event_t event);
static void set_rx_enabled(bool enabled);
static void stop_stream_tx_locked(void);
static esp_err_t send_stream_end_if_active(const char *reason);
static esp_err_t start_current_audio_stream(void);
static void finish_submit_result(esp_err_t ret);

static void drain_pending_commands(void)
{
    ai_command_t cmd = {0};

    while (s_ai.queue != NULL &&
           xQueueReceive(s_ai.queue, &cmd, 0) == pdTRUE) {
        ai_service_free_command(&cmd);
    }
}

static bool session_matches_optional(const ws_client_result_t *result)
{
    return ai_service_session_matches_optional(result->session_id);
}

static bool session_matches_required(const ws_client_result_t *result)
{
    return ai_service_session_matches_required(result->session_id);
}

static bool turn_matches_required(const ws_client_result_t *result)
{
    return ai_service_turn_matches_required(result->turn_id);
}

static bool current_turn_event_matches(const ws_client_result_t *result, const char *event)
{
    return event != NULL &&
           strcmp(result->event, event) == 0 &&
           session_matches_required(result) &&
           turn_matches_required(result);
}

static void stop_audio_playback_best_effort(void)
{
    if (s_playback_token == AUDIO_SERVICE_TOKEN_NONE) {
        return;
    }

#ifdef AI_SERVICE_TEST_HOOKS
    s_test_playback.stop_count++;
    s_playback_token = AUDIO_SERVICE_TOKEN_NONE;
    return;
#endif

    esp_err_t ret = audio_service_stop_output(&s_playback_token);
    if (ret != ESP_OK && ret != ESP_ERR_INVALID_STATE) {
        ESP_LOGW(TAG, "stop playback failed: %s", esp_err_to_name(ret));
    }
}

static void fill_playback_config(audio_output_config_t *out,
                                 const cloud_audio_stream_config_t *in)
{
    *out = (audio_output_config_t){
        .sample_rate_hz = in != NULL && in->sample_rate > 0 ?
            (uint32_t)in->sample_rate : AUDIO_SERVICE_DEFAULT_SAMPLE_RATE_HZ,
        .channel_count = in != NULL && in->channels > 0 ?
            (uint8_t)in->channels : AUDIO_SERVICE_DEFAULT_CHANNEL_COUNT,
        .bits_per_sample = in != NULL && in->bits_per_sample > 0 ?
            (uint8_t)in->bits_per_sample : AUDIO_SERVICE_DEFAULT_BITS_PER_SAMPLE,
        .volume = AUDIO_SERVICE_DEFAULT_VOLUME,
    };
}

static esp_err_t write_playback_pcm(const uint8_t *pcm, size_t pcm_len)
{
    size_t offset = 0;

    if (pcm == NULL || pcm_len == 0) {
        return ESP_OK;
    }

#ifdef AI_SERVICE_TEST_HOOKS
    s_test_playback.write_count++;
    s_test_playback.written_bytes += pcm_len;
    return ESP_OK;
#endif

    /* 播放长 TTS 时分片写入，片间消费取消/结束命令，避免 BOOT 退出被整段音频阻塞。 */
    while (offset < pcm_len) {
        esp_err_t ret = consume_pending_control();
        if (ret != ESP_OK) {
            stop_audio_playback_best_effort();
            return ret;
        }

        size_t chunk_len = pcm_len - offset;
        if (chunk_len > AI_SERVICE_PLAYBACK_WRITE_SLICE_BYTES) {
            chunk_len = AI_SERVICE_PLAYBACK_WRITE_SLICE_BYTES;
        }

        int written = audio_service_write_output(s_playback_token,
                                                 pcm + offset,
                                                 chunk_len,
                                                 AI_SERVICE_PLAYBACK_WRITE_TIMEOUT_MS);
        if (written < 0 || (size_t)written != chunk_len) {
            ESP_LOGW(TAG,
                     "write playback failed: written=%d expected=%u",
                     written,
                     (unsigned)chunk_len);
            stop_audio_playback_best_effort();
            return ESP_FAIL;
        }

        offset += (size_t)written;
    }

    return ESP_OK;
}

static esp_err_t play_audio_chunk(const ws_client_result_t *result)
{
    audio_output_config_t playback_config;

    if (result->pcm == NULL || result->pcm_len == 0) {
        return ESP_OK;
    }

    fill_playback_config(&playback_config, &result->audio_config);

    stop_audio_playback_best_effort();

    esp_err_t ret = audio_service_start_output(&playback_config, &s_playback_token);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "start playback failed: %s", esp_err_to_name(ret));
        return ret;
    }

    ret = write_playback_pcm(result->pcm, result->pcm_len);
    if (ret != ESP_OK) {
        return ret;
    }

    ret = audio_service_stop_output(&s_playback_token);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "finish playback failed: %s", esp_err_to_name(ret));
        return ret;
    }

    return ESP_OK;
}

static esp_err_t apply_audio_chunk_if_current(const ws_client_result_t *result,
                                             uint32_t generation,
                                             bool require_turn,
                                             bool *applied)
{
    if (applied != NULL) {
        *applied = false;
    }

    bool current = ai_service_update_audio_chunk(generation,
                                                 result->session_id,
                                                 result->turn_id,
                                                 require_turn,
                                                 result->text,
                                                 result->pcm_len);

    if (!current) {
        ESP_LOGI(TAG, "drop stale audio_chunk session=%s turn=%s",
                 result->session_id,
                 result->turn_id);
        return ESP_OK;
    }

    if (applied != NULL) {
        *applied = true;
    }

    ESP_LOGI(TAG,
             "audio reply chunk=%ld bytes_len=%u pcm_len=%u duration_ms=%u text=%s",
             (long)result->chunk_index,
             (unsigned)result->bytes_len,
             (unsigned)result->pcm_len,
             (unsigned)result->duration_ms,
             result->text);
    ai_service_publish_audio_reply();

    esp_err_t ret = play_audio_chunk(result);
    if (ret == AI_SERVICE_FLOW_DONE) {
        return ret;
    }
    if (ret != ESP_OK) {
        ai_service_set_error("AI Error", ret);
        return ret;
    }

    return ESP_OK;
}

static bool current_reply_text_event_matches(const ws_client_result_t *result)
{
    return strcmp(result->event, "reply_text") == 0 &&
           session_matches_required(result) &&
           (result->turn_id[0] == '\0' || turn_matches_required(result));
}

static esp_err_t handle_reply_text(const ws_client_result_t *result)
{
    if (!current_reply_text_event_matches(result)) {
        ESP_LOGI(TAG,
                 "drop stale reply_text session=%s turn=%s",
                 result->session_id,
                 result->turn_id);
        return ESP_OK;
    }
    if (result->text[0] == '\0') {
        return ESP_OK;
    }

    ESP_LOGI(TAG,
             "reply_text session=%s turn=%s text=%s",
             result->session_id,
             result->turn_id,
             result->text);
    ai_service_set_state(AI_SERVICE_STATE_SPEAKING,
                         true,
                         ESP_OK,
                         result->text,
                         AI_SERVICE_EVENT_REPLY_TEXT);
    return ESP_OK;
}

/* 新下行主路径：binary PCM 不带 metadata，播放参数沿用 connect_ack 的 output config。 */
static esp_err_t ensure_stream_playback_started(const ws_client_result_t *result)
{
    audio_output_config_t playback_config;

    if (s_playback_token != AUDIO_SERVICE_TOKEN_NONE) {
        return ESP_OK;
    }

    fill_playback_config(&playback_config, &result->audio_config);
#ifdef AI_SERVICE_TEST_HOOKS
    s_playback_token = 1U;
    s_test_playback.start_count++;
    s_test_playback.last_config = playback_config;
    return ESP_OK;
#endif

    esp_err_t ret = audio_service_start_output(&playback_config, &s_playback_token);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "start stream playback failed: %s", esp_err_to_name(ret));
    }
    return ret;
}

static esp_err_t apply_stream_data_if_current(const ws_client_result_t *result)
{
    if (!ai_service_session_is_open()) {
        ESP_LOGI(TAG, "drop stream PCM: session closed");
        return ESP_OK;
    }
    if (result->pcm == NULL || result->pcm_len == 0) {
        return ESP_OK;
    }

    esp_err_t ret = ensure_stream_playback_started(result);
    if (ret != ESP_OK) {
        return ret;
    }

    return write_playback_pcm(result->pcm, result->pcm_len);
}

static bool recover_cloud_busy(const ws_client_result_t *result)
{
    if (strcmp(result->code, "voice_pipeline_busy") != 0) {
        return false;
    }

    /*
     * Cloud busy 只表示上一轮 voice worker 还没完全收口。
     * 设备侧保留 session，清掉本地 turn，再回 LISTENING 等用户重试。
     */
    ESP_LOGW(TAG,
             "cloud voice pipeline busy session=%s turn=%s",
             result->session_id,
             result->turn_id);
    ai_service_begin_cancel();
    ai_service_clear_turn_reply();
    ai_service_drain_pending_sr_events();
    ai_service_set_state(AI_SERVICE_STATE_LISTENING,
                         true,
                         ESP_OK,
                         "AI Busy",
                         AI_SERVICE_EVENT_LISTENING);
    return true;
}

static void map_cloud_error(const ws_client_result_t *result)
{
    ai_service_set_error("AI Error", result->error == ESP_OK ? ESP_FAIL : result->error);
}

static bool is_reconnect_result(const ws_client_result_t *result)
{
    return result->type == WS_CLIENT_RESULT_DISCONNECT ||
           result->type == WS_CLIENT_RESULT_TRANSPORT_CLOSED ||
           result->type == WS_CLIENT_RESULT_TRANSPORT_ERROR;
}

static bool is_session_timeout_disconnect(const ws_client_result_t *result)
{
    if (result->type != WS_CLIENT_RESULT_DISCONNECT ||
        !session_matches_optional(result)) {
        return false;
    }
    return strcmp(result->reason, "idle_timeout") == 0 ||
           strcmp(result->reason, "audio_stream_idle_timeout") == 0 ||
           strcmp(result->reason, "asr_text_timeout") == 0;
}

static bool is_reconnect_error(esp_err_t ret)
{
    return ret == ESP_ERR_INVALID_STATE || ret == ESP_FAIL;
}

static esp_err_t result_error_or_fail(const ws_client_result_t *result)
{
    if (is_reconnect_result(result)) {
        return AI_SERVICE_RECONNECT_REQUIRED;
    }
    return result->error == ESP_OK ? ESP_FAIL : result->error;
}

static void set_rx_enabled(bool enabled)
{
    ai_service_lock();
    s_ai.rx_enabled = enabled;
    if (!enabled) {
        s_ai.rx_receiving = false;
    }
    ai_service_unlock();

    if (s_ai.rx_worker != NULL) {
        xTaskNotifyGive(s_ai.rx_worker);
    }
}

static bool rx_should_run(void)
{
    bool should_run;

    ai_service_lock();
    should_run = s_ai.run_enabled &&
                 s_ai.rx_enabled &&
                 s_ai.snapshot.session_open &&
                 s_ai.client != NULL;
    ai_service_unlock();
    return should_run;
}

static void set_rx_receiving(bool receiving)
{
    ai_service_lock();
    s_ai.rx_receiving = receiving;
    ai_service_unlock();
}

static bool stream_tx_active(void)
{
    bool active;

    ai_service_lock();
    active = s_ai.stream_active;
    ai_service_unlock();
    return active;
}

static void stop_stream_tx_locked(void)
{
    s_ai.stream_active = false;
}

static void stop_stream_tx(void)
{
    ai_service_lock();
    stop_stream_tx_locked();
    ai_service_unlock();
}

static void make_stream_id_locked(void)
{
    ++s_ai.stream_counter;
    (void)snprintf(s_ai.stream_id,
                   sizeof(s_ai.stream_id),
                   "stream_%08lx_%lld",
                   (unsigned long)s_ai.stream_counter,
                   (long long)ai_service_now_ms());
}

static bool copy_active_stream_ids(char *session_id,
                                   size_t session_size,
                                   char *turn_id,
                                   size_t turn_size,
                                   char *stream_id,
                                   size_t stream_size,
                                   bool clear_active)
{
    bool active;

    ai_service_lock();
    active = s_ai.stream_active && s_ai.stream_id[0] != '\0';
    if (active) {
        ai_service_copy_text(session_id, session_size, s_ai.snapshot.session_id);
        ai_service_copy_text(turn_id, turn_size, s_ai.snapshot.turn_id);
        ai_service_copy_text(stream_id, stream_size, s_ai.stream_id);
        if (clear_active) {
            stop_stream_tx_locked();
        }
    }
    ai_service_unlock();
    return active;
}

static esp_err_t send_stream_end_if_active(const char *reason)
{
    char session_id[CLOUD_PROTOCOL_ID_MAX_LEN];
    char turn_id[CLOUD_PROTOCOL_ID_MAX_LEN];
    char stream_id[CLOUD_PROTOCOL_ID_MAX_LEN];

    if (!copy_active_stream_ids(session_id,
                                sizeof(session_id),
                                turn_id,
                                sizeof(turn_id),
                                stream_id,
                                sizeof(stream_id),
                                true)) {
        return ESP_OK;
    }

    ESP_LOGI(TAG,
             "ws send audio_stream_end session=%s turn=%s stream=%s reason=%s",
             session_id,
             turn_id,
             stream_id,
             reason != NULL ? reason : "");

    if (s_ai.client == NULL) {
        return ESP_OK;
    }
    return ws_client_send_audio_stream_end(s_ai.client, session_id, stream_id, reason);
}

static bool current_stream_event_matches(const ws_client_result_t *result)
{
    bool matched;

    ai_service_lock();
    matched = s_ai.snapshot.session_open &&
              result->session_id[0] != '\0' &&
              strcmp(result->session_id, s_ai.snapshot.session_id) == 0 &&
              (result->turn_id[0] == '\0' ||
               strcmp(result->turn_id, s_ai.snapshot.turn_id) == 0) &&
              (result->stream_id[0] == '\0' ||
               strcmp(result->stream_id, s_ai.stream_id) == 0);
    ai_service_unlock();
    return matched;
}

static esp_err_t handle_asr_partial(const ws_client_result_t *result)
{
    if (!current_stream_event_matches(result)) {
        ESP_LOGI(TAG,
                 "drop stale asr_partial session=%s turn=%s stream=%s",
                 result->session_id,
                 result->turn_id,
                 result->stream_id);
        return ESP_OK;
    }

    ESP_LOGI(TAG,
             "asr_partial session=%s turn=%s stream=%s text=%s",
             result->session_id,
             result->turn_id,
             result->stream_id,
             result->text);
    if (result->text[0] != '\0') {
        ai_service_set_state(AI_SERVICE_STATE_LISTENING,
                             true,
                             ESP_OK,
                             result->text,
                             AI_SERVICE_EVENT_LISTENING);
    }
    return ESP_OK;
}

static esp_err_t handle_asr_final(const ws_client_result_t *result)
{
    if (!current_stream_event_matches(result)) {
        ESP_LOGI(TAG,
                 "drop stale asr_final session=%s turn=%s stream=%s",
                 result->session_id,
                 result->turn_id,
                 result->stream_id);
        return ESP_OK;
    }

    ESP_LOGI(TAG,
             "asr_final session=%s turn=%s stream=%s text=%s",
             result->session_id,
             result->turn_id,
             result->stream_id,
             result->text);
    ai_service_set_state(AI_SERVICE_STATE_THINKING,
                         true,
                         ESP_OK,
                         "Thinking...",
                         AI_SERVICE_EVENT_THINKING);
    return ESP_OK;
}

static esp_err_t finish_remote_session_end(const char *reason)
{
    ESP_LOGI(TAG, "remote session ended reason=%s", reason != NULL ? reason : "");
    stop_stream_tx();
    ai_service_drain_pending_sr_events();
    stop_audio_playback_best_effort();
    ai_service_cleanup_runtime();
    ai_service_set_state(AI_SERVICE_STATE_IDLE, false, ESP_OK, "", AI_SERVICE_EVENT_DONE);
    return AI_SERVICE_FLOW_DONE;
}

static esp_err_t finish_remote_turn_cancelled(const ws_client_result_t *result)
{
    if (!session_matches_optional(result)) {
        return ESP_OK;
    }

    ESP_LOGI(TAG,
             "remote turn cancelled session=%s turn=%s reason=%s data=%s",
             result->session_id,
             result->turn_id,
             result->reason,
             result->data_json);
    ai_service_begin_cancel();
    ai_service_drain_pending_sr_events();
    stop_audio_playback_best_effort();
    ai_service_clear_turn_reply();
    ai_service_set_listening_state();
    return ESP_OK;
}

static esp_err_t consume_pending_control(void)
{
    ai_command_t cmd = {0};

    if (!ai_service_worker_enabled()) {
        handle_worker_disabled();
        return AI_SERVICE_FLOW_DONE;
    }

    if (s_ai.queue == NULL ||
        xQueueReceive(s_ai.queue, &cmd, 0) != pdTRUE) {
        return ESP_OK;
    }

    if (cmd.type == AI_CMD_CANCEL) {
        (void)handle_cancel();
        ai_service_free_command(&cmd);
        return AI_SERVICE_FLOW_DONE;
    }

    if (cmd.type == AI_CMD_END) {
        handle_end_with_reason(NULL);
        ai_service_free_command(&cmd);
        return AI_SERVICE_FLOW_DONE;
    }

    if (cmd.type == AI_CMD_SR_EVENT) {
        esp_err_t ret = ESP_OK;

        if (cmd.sr_event == SR_SERVICE_EVENT_SPEECH_START) {
            handle_sr_speech_start();
        } else if (cmd.sr_event == SR_SERVICE_EVENT_SPEECH_END ||
                   cmd.sr_event == SR_SERVICE_EVENT_TIMEOUT) {
            ret = handle_sr_speech_end(cmd.sr_event);
        }
        ai_service_free_command(&cmd);
        return ret;
    }

    /* Cloud 等待期间丢弃普通命令，避免并发 turn 破坏串行语义。 */
    ai_service_free_command(&cmd);
    return ESP_OK;
}

static esp_err_t wait_for_hello_ack(uint32_t generation)
{
    int64_t deadline = ai_service_now_ms() + AI_SERVICE_HELLO_TIMEOUT_MS;

    while (ai_service_now_ms() < deadline) {
        ws_client_result_t result;

        esp_err_t ret = consume_pending_control();
        if (ret != ESP_OK) {
            return ret;
        }

        ret = ws_client_recv_next_timeout(s_ai.client, &result, AI_SERVICE_RECV_POLL_TIMEOUT_MS);
        if (ret != ESP_OK) {
            return is_reconnect_error(ret) ? AI_SERVICE_RECONNECT_REQUIRED : ret;
        }

        switch (result.type) {
        case WS_CLIENT_RESULT_HELLO_ACK:
            return session_matches_optional(&result) ? ESP_OK : ESP_FAIL;
        case WS_CLIENT_RESULT_EVENT:
            if (strcmp(result.event, "reply_text") == 0) {
                ret = handle_reply_text(&result);
                if (ret != ESP_OK) {
                    return ret;
                }
            }
            break;
        case WS_CLIENT_RESULT_TIMEOUT:
            break;
        case WS_CLIENT_RESULT_AUDIO_CHUNK: {
            bool applied = false;
            ret = apply_audio_chunk_if_current(&result, generation, false, &applied);
            if (ret != ESP_OK) {
                return ret;
            }
            if (applied) {
                return ESP_OK;
            }
            break;
        }
        case WS_CLIENT_RESULT_STREAM_DATA:
            ret = apply_stream_data_if_current(&result);
            if (ret != ESP_OK) {
                return ret;
            }
            break;
        case WS_CLIENT_RESULT_CLOUD_ERROR:
            if (recover_cloud_busy(&result)) {
                return ESP_OK;
            }
            map_cloud_error(&result);
            return ESP_FAIL;
        default:
            if (is_session_timeout_disconnect(&result)) {
                return finish_remote_session_end(result.reason);
            }
            return result_error_or_fail(&result);
        }
    }

    return ESP_ERR_TIMEOUT;
}

static bool session_event_matches_optional(const ws_client_result_t *result, const char *event)
{
    return event != NULL &&
           strcmp(result->event, event) == 0 &&
           session_matches_optional(result);
}

static esp_err_t wait_for_hello_warmup(uint32_t generation)
{
    int64_t deadline = ai_service_now_ms() + (int64_t)s_ai.recv_watchdog_timeout_ms;
    bool hello_ack_seen = false;

    while (ai_service_now_ms() < deadline) {
        ws_client_result_t result;

        esp_err_t ret = consume_pending_control();
        if (ret != ESP_OK) {
            return ret;
        }

        ret = ws_client_recv_next_timeout(s_ai.client, &result, AI_SERVICE_RECV_POLL_TIMEOUT_MS);
        if (ret != ESP_OK) {
            return is_reconnect_error(ret) ? AI_SERVICE_RECONNECT_REQUIRED : ret;
        }

        switch (result.type) {
        case WS_CLIENT_RESULT_HELLO_ACK:
            if (!session_matches_optional(&result)) {
                return ESP_FAIL;
            }
            hello_ack_seen = true;
            break;
        case WS_CLIENT_RESULT_EVENT:
            if (strcmp(result.event, "reply_text") == 0) {
                ret = handle_reply_text(&result);
                if (ret != ESP_OK) {
                    return ret;
                }
                break;
            }
            if (hello_ack_seen && session_event_matches_optional(&result, "wake_done")) {
                ESP_LOGI(TAG, "wake greeting done session=%s", result.session_id);
                stop_audio_playback_best_effort();
                return ESP_OK;
            }
            break;
        case WS_CLIENT_RESULT_TIMEOUT:
            break;
        case WS_CLIENT_RESULT_AUDIO_CHUNK: {
            bool applied = false;
            ret = apply_audio_chunk_if_current(&result, generation, false, &applied);
            if (ret != ESP_OK) {
                return ret;
            }
            break;
        }
        case WS_CLIENT_RESULT_STREAM_DATA:
            ret = apply_stream_data_if_current(&result);
            if (ret != ESP_OK) {
                return ret;
            }
            break;
        case WS_CLIENT_RESULT_CLOUD_ERROR:
            if (recover_cloud_busy(&result)) {
                return ESP_OK;
            }
            map_cloud_error(&result);
            return ESP_FAIL;
        default:
            if (is_session_timeout_disconnect(&result)) {
                return finish_remote_session_end(result.reason);
            }
            return result_error_or_fail(&result);
        }
    }

    return ESP_ERR_TIMEOUT;
}

static esp_err_t connect_hello_once(uint32_t generation, bool cold_start_warmup)
{
    ws_client_config_t ws_config;
    ws_client_result_t result;
    char session_id[CLOUD_PROTOCOL_ID_MAX_LEN];

    ai_service_cleanup_runtime();

    ws_client_config_init_defaults(&ws_config);
    ws_config.uri = s_ai.cloud_uri;
    ws_config.device_id = s_ai.device_id;
    ws_config.output_audio_config.gain_db = AI_SERVICE_OUTPUT_GAIN_DB;

    esp_err_t ret = ws_client_create(&s_ai.client, &ws_config);
    if (ret != ESP_OK) {
        return ret;
    }

    ret = ws_client_connect(s_ai.client, &result);
    if (ret != ESP_OK) {
        ai_service_cleanup_runtime();
        return is_reconnect_error(ret) ? AI_SERVICE_RECONNECT_REQUIRED : ret;
    }
    if (result.type != WS_CLIENT_RESULT_CONNECT_ACK || !result.accepted) {
        ai_service_cleanup_runtime();
        return ESP_FAIL;
    }

    ai_service_copy_session_id(session_id, sizeof(session_id));
    ret = ws_client_send_hello(s_ai.client, session_id, cold_start_warmup);
    if (ret != ESP_OK) {
        ai_service_cleanup_runtime();
        return is_reconnect_error(ret) ? AI_SERVICE_RECONNECT_REQUIRED : ret;
    }

    ret = cold_start_warmup ? wait_for_hello_warmup(generation) :
        wait_for_hello_ack(generation);
    if (ret != ESP_OK && ret != AI_SERVICE_FLOW_DONE) {
        ai_service_cleanup_runtime();
    }
    return ret;
}

static esp_err_t connect_hello_with_retries(uint32_t generation,
                                            bool include_initial_attempt,
                                            bool cold_start_warmup)
{
    uint32_t attempts = include_initial_attempt ? (AI_SERVICE_RECONNECT_MAX_ATTEMPTS + 1U)
                                                : AI_SERVICE_RECONNECT_MAX_ATTEMPTS;
    esp_err_t ret = ESP_FAIL;

    for (uint32_t attempt = 0; attempt < attempts; ++attempt) {
        if (attempt > 0 || !include_initial_attempt) {
            ESP_LOGW(TAG, "AI reconnect attempt %u/%u",
                     include_initial_attempt ? attempt : attempt + 1U,
                     AI_SERVICE_RECONNECT_MAX_ATTEMPTS);
        }

        ret = connect_hello_once(generation, cold_start_warmup);
        if (ret == ESP_OK || ret == AI_SERVICE_FLOW_DONE) {
            return ret;
        }
        if (ret != AI_SERVICE_RECONNECT_REQUIRED) {
            return ret;
        }
    }

    return ret;
}

static esp_err_t reconnect_to_listening(void)
{
    uint32_t generation;

    ai_service_begin_reconnect(&generation);

    stop_audio_playback_best_effort();
    ai_service_set_connecting_state();
    esp_err_t ret = connect_hello_with_retries(generation, false, false);
    if (ret == ESP_OK) {
        ai_service_drain_pending_sr_events();
        ai_service_set_listening_state();
        return start_current_audio_stream();
    }
    if (ret == AI_SERVICE_FLOW_DONE) {
        return ret;
    }

    ai_service_set_error("Disconnected",
                         ret == AI_SERVICE_RECONNECT_REQUIRED ? ESP_ERR_INVALID_STATE : ret);
    ai_service_cleanup_runtime();
    return ret;
}

static esp_err_t start_current_audio_stream(void)
{
    char session_id[CLOUD_PROTOCOL_ID_MAX_LEN];
    char turn_id[CLOUD_PROTOCOL_ID_MAX_LEN];
    char stream_id[CLOUD_PROTOCOL_ID_MAX_LEN];
    char trace_id[CLOUD_PROTOCOL_ID_MAX_LEN];
    uint32_t generation;

    if (s_ai.client == NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    /*
     * 阶段 1/2：先清空 WakeNet 前后的旧 AFE PCM，再登记本轮 turn/stream。
     * 后续 TX worker 只从 SR 环形缓冲读新帧，不再等待本地 VAD 收口。
     */
    (void)sr_service_stream_reset();
    ai_service_lock();
    ++s_ai.generation;
    generation = s_ai.generation;
    ai_service_make_turn_id();
    make_stream_id_locked();
    s_ai.stream_generation = generation;
    s_ai.stream_active = false;
    ai_service_copy_text(session_id, sizeof(session_id), s_ai.snapshot.session_id);
    ai_service_copy_text(turn_id, sizeof(turn_id), s_ai.snapshot.turn_id);
    ai_service_copy_text(stream_id, sizeof(stream_id), s_ai.stream_id);
    ai_service_unlock();

    (void)snprintf(trace_id,
                   sizeof(trace_id),
                   "trace_stream_%08lx",
                   (unsigned long)s_ai.stream_counter);

    ESP_LOGI(TAG,
             "ws send audio_stream_start session=%s turn=%s stream=%s",
             session_id,
             turn_id,
             stream_id);

    esp_err_t ret = ws_client_send_audio_stream_start(s_ai.client,
                                                      session_id,
                                                      turn_id,
                                                      stream_id,
                                                      trace_id);
    if (ret != ESP_OK) {
        return is_reconnect_error(ret) ? AI_SERVICE_RECONNECT_REQUIRED : ret;
    }

    ai_service_lock();
    if (s_ai.generation == generation &&
        strcmp(s_ai.stream_id, stream_id) == 0 &&
        s_ai.snapshot.session_open) {
        s_ai.stream_active = true;
    }
    ai_service_unlock();

    set_rx_enabled(true);
    return ESP_OK;
}

static void handle_start_session(void)
{
    if (!ai_service_worker_enabled()) {
        return;
    }

    if (s_ai.cloud_uri[0] == '\0') {
        ai_service_set_error("AI Not Configured", ESP_ERR_INVALID_STATE);
        return;
    }

    if (!network_service_is_connected()) {
        ai_service_set_error("Network Offline", ESP_ERR_INVALID_STATE);
        return;
    }

    if (ai_service_session_is_open() && s_ai.client != NULL) {
        ESP_LOGI(TAG, "AI start session ignored: already open");
        return;
    }

    ai_service_cleanup_runtime();

    uint32_t generation = 0;
    ai_service_begin_session(&generation);

    esp_err_t ret = connect_hello_with_retries(generation, true, true);
    if (ret != ESP_OK) {
        if (ret == AI_SERVICE_FLOW_DONE) {
            return;
        }
        if (ai_service_can_report_flow_error()) {
            ai_service_set_error(ret == ESP_ERR_TIMEOUT ? "Timeout" :
                                 ret == AI_SERVICE_RECONNECT_REQUIRED ? "Disconnected" : "AI Error",
                                 ret == AI_SERVICE_RECONNECT_REQUIRED ? ESP_ERR_INVALID_STATE : ret);
        }
        ai_service_cleanup_runtime();
        return;
    }

    vTaskDelay(pdMS_TO_TICKS(AI_SERVICE_WAKE_TAIL_GUARD_MS));
    if (consume_pending_control() != ESP_OK) {
        return;
    }

    if (ai_service_is_current_active(generation) && s_ai.client != NULL) {
        ai_service_drain_pending_sr_events();
        ai_service_set_listening_state();
        ret = start_current_audio_stream();
        if (ret != ESP_OK) {
            finish_submit_result(ret);
        }
    }
}

static esp_err_t send_current_audio_turn(const void *pcm,
                                         size_t pcm_len,
                                         uint32_t duration_ms)
{
    cloud_audio_stream_config_t audio_config;
    char session_id[CLOUD_PROTOCOL_ID_MAX_LEN];
    char turn_id[CLOUD_PROTOCOL_ID_MAX_LEN];
    int64_t send_started_ms = ai_service_now_ms();

    cloud_protocol_default_audio_config(&audio_config);
    ai_service_copy_session_id(session_id, sizeof(session_id));
    ai_service_copy_turn_id(turn_id, sizeof(turn_id));

    ESP_LOGI(TAG,
             "ws send audio start session=%s turn=%s bytes=%u duration_ms=%u",
             session_id,
             turn_id,
             (unsigned)pcm_len,
             (unsigned)duration_ms);

    esp_err_t ret = ws_client_send_audio_turn(s_ai.client,
                                              session_id,
                                              turn_id,
                                              &audio_config,
                                              pcm,
                                              pcm_len,
                                              duration_ms);
    ESP_LOGI(TAG,
             "ws send audio end session=%s turn=%s ret=%s elapsed_ms=%lld",
             session_id,
             turn_id,
             esp_err_to_name(ret),
             (long long)(ai_service_now_ms() - send_started_ms));
    if (ret != ESP_OK) {
        return is_reconnect_error(ret) ? AI_SERVICE_RECONNECT_REQUIRED : ret;
    }

    return ESP_OK;
}

static void finish_submit_result(esp_err_t ret)
{
    if (ret == ESP_OK || ret == AI_SERVICE_FLOW_DONE) {
        return;
    }

    if (ret == AI_SERVICE_RECONNECT_REQUIRED) {
        (void)reconnect_to_listening();
        return;
    }

    if (ai_service_can_report_flow_error()) {
        ai_service_set_error("AI Error", ret);
    }
    ai_service_cleanup_runtime();
}

static void handle_submit_pcm_turn(ai_command_t *cmd)
{
    ai_service_state_t state = AI_SERVICE_STATE_IDLE;
    bool session_open = false;

    if (!ai_service_can_submit_turn(&state, &session_open) ||
        s_ai.client == NULL ||
        state != AI_SERVICE_STATE_LISTENING) {
        ESP_LOGW(TAG,
                 "drop PCM turn: session_open=%d client=%d state=%d",
                 session_open ? 1 : 0,
                 s_ai.client != NULL ? 1 : 0,
                 (int)state);
        return;
    }

    uint32_t generation;
    ai_service_begin_audio_turn("Thinking...", &generation);
    esp_err_t ret = send_current_audio_turn(cmd->pcm,
                                            cmd->pcm_len,
                                            cmd->duration_ms);
    finish_submit_result(ret);
}

static void discard_sr_speech_end_audio(void)
{
    uint8_t *pcm = NULL;
    size_t pcm_len = 0;
    uint32_t duration_ms = 0;

    if (sr_service_take_speech_end_audio(&pcm, &pcm_len, &duration_ms) == ESP_OK) {
        sr_service_release_speech_audio(pcm);
    }
}

static esp_err_t handle_sr_speech_end(sr_service_event_t event)
{
    /*
     * 流式 ASR 主路径不再等待本地 VAD 分段。
     * SR 仍保留 SPEECH_END/TIMEOUT 诊断事件，但业务音频从 stream ring 连续上传。
     */
    ESP_LOGI(TAG, "drop SR segmented speech event=%d: streaming ASR is active path", (int)event);
    discard_sr_speech_end_audio();
    return ESP_OK;
}

static void handle_sr_event(sr_service_event_t event)
{
    ai_service_snapshot_t snap;

    ai_service_get_snapshot(&snap);
    ESP_LOGI(TAG,
             "SR event=%d state=%d session_open=%d turn=%s",
             (int)event,
             (int)snap.state,
             snap.session_open ? 1 : 0,
             snap.turn_id);

    switch (event) {
    case SR_SERVICE_EVENT_WAKE_WORD:
        if (!ai_service_session_is_open() || s_ai.client == NULL) {
            handle_start_session();
        } else if (!stream_tx_active()) {
            esp_err_t ret = start_current_audio_stream();
            if (ret != ESP_OK) {
                finish_submit_result(ret);
            }
        } else {
            ESP_LOGI(TAG, "drop wake word: audio stream already active");
        }
        break;
    case SR_SERVICE_EVENT_SPEECH_START:
        handle_sr_speech_start();
        break;
    case SR_SERVICE_EVENT_SPEECH_END:
    case SR_SERVICE_EVENT_TIMEOUT:
        (void)handle_sr_speech_end(event);
        break;
    case SR_SERVICE_EVENT_INTERRUPT:
        ESP_LOGI(TAG, "drop SR interrupt: barge-in disabled");
        break;
    case SR_SERVICE_EVENT_ERROR:
        ai_service_set_error("SR Error", ESP_FAIL);
        break;
    default:
        break;
    }
}

static esp_err_t send_cancel_for_current_turn(const char *reason)
{
    char session_id[CLOUD_PROTOCOL_ID_MAX_LEN];
    char turn_id[CLOUD_PROTOCOL_ID_MAX_LEN];

    ai_service_copy_session_id(session_id, sizeof(session_id));
    ai_service_copy_turn_id(turn_id, sizeof(turn_id));
    if (s_ai.client == NULL || session_id[0] == '\0' || turn_id[0] == '\0') {
        return ESP_OK;
    }

    return ws_client_cancel_turn(s_ai.client, session_id, turn_id, reason);
}

static esp_err_t handle_cancel(void)
{
    esp_err_t ret = ESP_OK;

    if (!ai_service_session_is_open()) {
        ai_service_set_state(AI_SERVICE_STATE_IDLE, false, ESP_OK, "", AI_SERVICE_EVENT_DONE);
        return ESP_OK;
    }

    ai_service_begin_cancel();
    drain_pending_commands();
    stop_audio_playback_best_effort();
    ret = send_cancel_for_current_turn("user_cancel");

    ai_service_clear_turn_reply();

    if (ret != ESP_OK && is_reconnect_error(ret)) {
        return reconnect_to_listening();
    }

    ai_service_set_listening_state();
    return ESP_OK;
}

static void handle_sr_speech_start(void)
{
    ai_service_snapshot_t snap;

    ai_service_get_snapshot(&snap);
    ESP_LOGI(TAG,
             "SR speech start state=%d session_open=%d turn=%s",
             (int)snap.state,
             snap.session_open ? 1 : 0,
             snap.turn_id);
}

static void handle_end_with_reason(const char *reason)
{
    char session_id[CLOUD_PROTOCOL_ID_MAX_LEN];

    ai_service_begin_cancel();
    ai_service_drain_pending_sr_events();
    stop_audio_playback_best_effort();
    (void)send_stream_end_if_active(reason != NULL ? reason : "session_end");
    ai_service_copy_session_id(session_id, sizeof(session_id));
    if (s_ai.client != NULL && session_id[0] != '\0') {
        (void)ws_client_end_session(s_ai.client, session_id, reason);
    }
    ai_service_cleanup_runtime();
    ai_service_set_state(AI_SERVICE_STATE_IDLE, false, ESP_OK, "", AI_SERVICE_EVENT_DONE);
}

static bool worker_has_session_client(void)
{
    ai_service_snapshot_t snap;

    ai_service_get_snapshot(&snap);
    return snap.session_open && s_ai.client != NULL;
}

static uint32_t current_generation(void)
{
    return ai_service_current_generation();
}

static void handle_cloud_failure(const char *message, esp_err_t ret)
{
    stop_audio_playback_best_effort();
    if (ai_service_can_report_flow_error()) {
        ai_service_set_error(message, ret == ESP_OK ? ESP_FAIL : ret);
    }
    ai_service_cleanup_runtime();
}

static esp_err_t process_cloud_result(const ws_client_result_t *result)
{
    esp_err_t ret;

    switch (result->type) {
    case WS_CLIENT_RESULT_TIMEOUT:
    case WS_CLIENT_RESULT_HELLO_ACK:
        return ESP_OK;

    case WS_CLIENT_RESULT_EVENT:
        if (session_event_matches_optional(result, "session_ended")) {
            return finish_remote_session_end("session_ended");
        }
        if (strcmp(result->event, "asr_partial") == 0) {
            return handle_asr_partial(result);
        }
        if (strcmp(result->event, "asr_final") == 0) {
            return handle_asr_final(result);
        }
        if (strcmp(result->event, "reply_text") == 0) {
            return handle_reply_text(result);
        }
        if (strcmp(result->event, "turn_cancelled") == 0 &&
            session_matches_required(result)) {
            return finish_remote_turn_cancelled(result);
        }
        if (strcmp(result->event, "control_probe_done") == 0 &&
            session_matches_required(result)) {
            ESP_LOGI(TAG,
                     "control probe done session=%s probe_turn=%s data=%s",
                     result->session_id,
                     result->turn_id,
                     result->data_json);
            return ESP_OK;
        }
        if (session_event_matches_optional(result, "wake_done")) {
            ESP_LOGI(TAG, "wake greeting done session=%s", result->session_id);
            stop_audio_playback_best_effort();
            ai_service_drain_pending_sr_events();
            ai_service_set_listening_state();
            return ESP_OK;
        }
        if (current_turn_event_matches(result, "turn_done")) {
            ESP_LOGI(TAG,
                     "audio turn done session=%s turn=%s",
                     result->session_id,
                     result->turn_id);
            stop_audio_playback_best_effort();
            ai_service_drain_pending_sr_events();
            ai_service_set_listening_state();
            return ESP_OK;
        }
        return ESP_OK;

    case WS_CLIENT_RESULT_AUDIO_CHUNK:
        ret = apply_audio_chunk_if_current(result,
                                           current_generation(),
                                           result->turn_id[0] != '\0',
                                           NULL);
        if (ret != ESP_OK && ret != AI_SERVICE_FLOW_DONE) {
            handle_cloud_failure("AI Error", ret);
        }
        return ret;

    case WS_CLIENT_RESULT_STREAM_DATA:
        ret = apply_stream_data_if_current(result);
        if (ret != ESP_OK && ret != AI_SERVICE_FLOW_DONE) {
            handle_cloud_failure("AI Error", ret);
        }
        return ret;

    case WS_CLIENT_RESULT_CLOUD_ERROR:
        if (recover_cloud_busy(result)) {
            return ESP_OK;
        }
        map_cloud_error(result);
        ai_service_cleanup_runtime();
        return AI_SERVICE_FLOW_DONE;

    default:
        if (is_session_timeout_disconnect(result)) {
            return finish_remote_session_end(result->reason);
        }
        ret = result_error_or_fail(result);
        handle_cloud_failure(ret == AI_SERVICE_RECONNECT_REQUIRED ? "Disconnected" : "AI Error",
                             ret == AI_SERVICE_RECONNECT_REQUIRED ? ESP_ERR_INVALID_STATE : ret);
        return ret;
    }
}

static void handle_recv_watchdog_timeout(void)
{
    ai_service_snapshot_t snap;
    char session_id[CLOUD_PROTOCOL_ID_MAX_LEN];

    ai_service_get_snapshot(&snap);
    if (!snap.session_open || s_ai.client == NULL) {
        return;
    }

    ESP_LOGW(TAG,
             "AI recv watchdog timeout: state=%d reason=%s",
             (int)snap.state,
             AI_SERVICE_RECV_WATCHDOG_REASON);

    ai_service_begin_cancel();
    stop_audio_playback_best_effort();
    (void)send_stream_end_if_active(AI_SERVICE_RECV_WATCHDOG_REASON);
    ai_service_copy_session_id(session_id, sizeof(session_id));
    if (session_id[0] != '\0') {
        (void)ws_client_end_session(s_ai.client, session_id, AI_SERVICE_RECV_WATCHDOG_REASON);
    }
    ai_service_cleanup_runtime();

    ai_service_drain_pending_sr_events();
    ai_service_set_state(AI_SERVICE_STATE_IDLE, false, ESP_OK, "AI Ready", AI_SERVICE_EVENT_IDLE);
}

void ai_service_worker_handle_command(ai_command_t *cmd)
{
    switch (cmd->type) {
    case AI_CMD_START_SESSION:
        handle_start_session();
        break;
    case AI_CMD_SUBMIT_PCM_TURN:
        handle_submit_pcm_turn(cmd);
        break;
    case AI_CMD_SR_EVENT:
        handle_sr_event(cmd->sr_event);
        break;
    case AI_CMD_CANCEL:
        handle_cancel();
        break;
    case AI_CMD_END:
        handle_end_with_reason(NULL);
        break;
    default:
        break;
    }

    ai_service_free_command(cmd);
}

static void wait_until_worker_enabled(void)
{
    while (!ai_service_worker_enabled()) {
        (void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    }
}

static void handle_worker_disabled(void)
{
    char session_id[CLOUD_PROTOCOL_ID_MAX_LEN];

    /*
     * App AI 模式退出后，队列里的旧 wake / PCM 命令必须丢弃。
     * 否则下一次 BOOT 进入 AI 模式时，worker 可能消费旧命令并误开 session。
     */
    drain_pending_commands();

    if (!ai_service_session_is_open() &&
        s_ai.client == NULL &&
        s_playback_token == AUDIO_SERVICE_TOKEN_NONE) {
        return;
    }

    ai_service_begin_cancel();
    stop_audio_playback_best_effort();
    (void)send_stream_end_if_active("app_disabled");
    ai_service_copy_session_id(session_id, sizeof(session_id));
    if (s_ai.client != NULL && session_id[0] != '\0') {
        (void)ws_client_end_session(s_ai.client, session_id, "app_disabled");
    }
    ai_service_cleanup_runtime();
    ai_service_clear_turn_reply();
    ai_service_set_state(AI_SERVICE_STATE_IDLE, false, ESP_OK, "", AI_SERVICE_EVENT_DONE);
}

void ai_service_worker_task(void *arg)
{
    (void)arg;
    uint8_t stream_buf[SR_SERVICE_STREAM_READ_BYTES];

    while (true) {
        ai_command_t cmd = {0};

        if (!ai_service_worker_enabled()) {
            handle_worker_disabled();
            wait_until_worker_enabled();
            continue;
        }

        if (!worker_has_session_client()) {
            if (s_ai.client != NULL && !ai_service_session_is_open()) {
                ai_service_cleanup_runtime();
            }
            if (xQueueReceive(s_ai.queue, &cmd, pdMS_TO_TICKS(AI_SERVICE_QUEUE_WAIT_MS)) == pdTRUE) {
                if (!ai_service_worker_enabled()) {
                    ai_service_free_command(&cmd);
                    continue;
                }
                ai_service_worker_handle_command(&cmd);
            }
            continue;
        }

        if (xQueueReceive(s_ai.queue, &cmd, 0) == pdTRUE) {
            if (!ai_service_worker_enabled()) {
                ai_service_free_command(&cmd);
                continue;
            }
            ai_service_worker_handle_command(&cmd);
            continue;
        }

        if (stream_tx_active()) {
            size_t read_size = 0;
            esp_err_t ret = sr_service_stream_read(stream_buf, sizeof(stream_buf), &read_size);
            if (ret != ESP_OK) {
                handle_cloud_failure("AI Error", ret);
                continue;
            }
            if (read_size > 0) {
                ret = ws_client_send_binary_stream_chunk(s_ai.client, stream_buf, read_size);
                if (ret != ESP_OK) {
                    handle_cloud_failure("Disconnected",
                                         is_reconnect_error(ret) ? ESP_ERR_INVALID_STATE : ret);
                }
                continue;
            }
            vTaskDelay(pdMS_TO_TICKS(AI_SERVICE_TX_POLL_MS));
            continue;
        }

        (void)ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(AI_SERVICE_TX_IDLE_WAIT_MS));
    }
}

void ai_service_rx_worker_task(void *arg)
{
    (void)arg;
    int64_t last_rx_progress_ms = 0;

    while (true) {
        if (!rx_should_run()) {
            set_rx_receiving(false);
            last_rx_progress_ms = 0;
            (void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
            continue;
        }

        if (last_rx_progress_ms == 0) {
            last_rx_progress_ms = ai_service_now_ms();
        }

        ws_client_result_t result;
        set_rx_receiving(true);
        esp_err_t ret = ws_client_recv_next_timeout(s_ai.client,
                                                    &result,
                                                    AI_SERVICE_RECV_POLL_TIMEOUT_MS);
        set_rx_receiving(false);

        int64_t now_ms = ai_service_now_ms();
        if (!rx_should_run()) {
            last_rx_progress_ms = 0;
            continue;
        }

        if (ret != ESP_OK) {
            handle_cloud_failure("Disconnected",
                                 is_reconnect_error(ret) ? ESP_ERR_INVALID_STATE : ret);
            last_rx_progress_ms = 0;
            continue;
        }

        if (result.type != WS_CLIENT_RESULT_TIMEOUT) {
            last_rx_progress_ms = now_ms;
            ret = process_cloud_result(&result);
            if (ret != ESP_OK && ret != AI_SERVICE_FLOW_DONE) {
                last_rx_progress_ms = 0;
            }
            continue;
        }

        if (now_ms - last_rx_progress_ms >= (int64_t)s_ai.recv_watchdog_timeout_ms) {
            handle_recv_watchdog_timeout();
            last_rx_progress_ms = 0;
        }
    }
}

#ifdef AI_SERVICE_TEST_HOOKS
static void ai_service_test_ensure_lock(void)
{
    if (s_ai.lock == NULL) {
        s_ai.lock = xSemaphoreCreateMutex();
    }
}

void ai_service_test_reset_runtime(void)
{
    if (s_ai.queue != NULL) {
        vQueueDelete(s_ai.queue);
        s_ai.queue = NULL;
    }
    if (s_ai.lock != NULL) {
        vSemaphoreDelete(s_ai.lock);
        s_ai.lock = NULL;
    }

    memset(&s_ai, 0, sizeof(s_ai));
    memset(&s_test_playback, 0, sizeof(s_test_playback));
    s_playback_token = AUDIO_SERVICE_TOKEN_NONE;
    ai_service_test_ensure_lock();
    s_ai.initialized = true;
    s_ai.run_enabled = true;
    s_ai.recv_watchdog_timeout_ms = AI_SERVICE_DEFAULT_RECV_WATCHDOG_TIMEOUT_MS;
    s_ai.snapshot.state = AI_SERVICE_STATE_IDLE;
    s_ai.snapshot.last_error = ESP_OK;
}

void ai_service_test_prepare_active_turn(const char *session_id, const char *turn_id)
{
    ai_service_test_ensure_lock();

    ai_service_lock();
    s_ai.generation = 1;
    s_ai.snapshot.session_open = true;
    s_ai.snapshot.state = AI_SERVICE_STATE_LISTENING;
    s_ai.snapshot.last_error = ESP_OK;
    s_ai.snapshot.reply_pcm_len = 0;
    ai_service_copy_text(s_ai.snapshot.session_id,
                         sizeof(s_ai.snapshot.session_id),
                         session_id);
    ai_service_copy_text(s_ai.snapshot.turn_id,
                         sizeof(s_ai.snapshot.turn_id),
                         turn_id);
    ai_service_copy_text(s_ai.snapshot.last_message,
                         sizeof(s_ai.snapshot.last_message),
                         "Listening...");
    ai_service_unlock();
}

void ai_service_test_attach_client(ws_client_t *client)
{
    s_ai.client = client;
}

esp_err_t ai_service_test_apply_cloud_result(const ws_client_result_t *result)
{
    if (result == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    return process_cloud_result(result);
}

void ai_service_test_trigger_recv_watchdog(void)
{
    handle_recv_watchdog_timeout();
}

void ai_service_test_get_playback_stats(ai_service_test_playback_stats_t *out)
{
    if (out == NULL) {
        return;
    }
    *out = s_test_playback;
}
#endif
