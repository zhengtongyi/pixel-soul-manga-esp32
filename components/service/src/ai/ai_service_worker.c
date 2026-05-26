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
static ai_service_test_cloud_stats_t s_test_cloud;
static esp_err_t s_test_wake_start_ret = ESP_OK;
static esp_err_t s_test_stream_reset_ret = ESP_OK;
static esp_err_t s_test_session_close_ret = ESP_OK;
#endif

static esp_err_t consume_pending_control(void);
static esp_err_t handle_cancel(void);
static void handle_end_with_reason(const char *reason);
static void handle_worker_disabled(void);
static void handle_sr_event(sr_service_event_t event);
static void set_rx_enabled(bool enabled);
static void set_input_audio_gate(bool open);
static void handle_server_message_timeout(void);
static void handle_cloud_failure_with_reason(const char *message,
                                             esp_err_t ret,
                                             const char *close_reason);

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

static bool active_output_context_exists(void)
{
    bool active;

    ai_service_lock();
    active = s_ai.snapshot.session_open && s_ai.snapshot.turn_id[0] != '\0';
    ai_service_unlock();
    return active;
}

static esp_err_t apply_stream_data_if_current(const ws_client_result_t *result)
{
    if (!active_output_context_exists()) {
        ESP_LOGI(TAG, "drop output PCM: no active output context");
        return ESP_OK;
    }
    if (result->pcm == NULL || result->pcm_len == 0) {
        return ESP_OK;
    }

    esp_err_t ret = ensure_stream_playback_started(result);
    if (ret != ESP_OK) {
        return ret;
    }

    ai_service_set_state(AI_SERVICE_STATE_SPEAKING,
                         true,
                         ESP_OK,
                         NULL,
                         AI_SERVICE_EVENT_SPEAKING);
    return write_playback_pcm(result->pcm, result->pcm_len);
}

static bool input_audio_gate_active(void)
{
    bool active;

    ai_service_lock();
    active = s_ai.input_audio_gate_open;
    ai_service_unlock();
    return active;
}

static void set_input_audio_gate(bool open)
{
    ai_service_lock();
    if (s_ai.input_audio_gate_open != open) {
#ifdef AI_SERVICE_TEST_HOOKS
        if (open) {
            s_test_cloud.gate_open_count++;
        } else {
            s_test_cloud.gate_close_count++;
        }
#endif
    }
    s_ai.input_audio_gate_open = open;
#ifdef AI_SERVICE_TEST_HOOKS
    s_test_cloud.gate_is_open = open;
#endif
    ai_service_unlock();
}

static esp_err_t send_wake_start_current(void)
{
    char session_id[CLOUD_PROTOCOL_ID_MAX_LEN];

    ai_service_copy_session_id(session_id, sizeof(session_id));
    if (session_id[0] == '\0') {
        return ESP_ERR_INVALID_STATE;
    }

#ifdef AI_SERVICE_TEST_HOOKS
    s_test_cloud.wake_start_count++;
    ai_service_copy_text(s_test_cloud.last_wake_session_id,
                         sizeof(s_test_cloud.last_wake_session_id),
                         session_id);
    return s_test_wake_start_ret;
#else
    if (s_ai.client == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    return ws_client_send_wake_start(s_ai.client,
                                     session_id,
                                     AI_SERVICE_WAKE_START_REASON,
                                     true);
#endif
}

static esp_err_t send_session_close_current(const char *reason)
{
    char session_id[CLOUD_PROTOCOL_ID_MAX_LEN];

    ai_service_copy_session_id(session_id, sizeof(session_id));
    if (session_id[0] == '\0') {
        return ESP_OK;
    }

#ifdef AI_SERVICE_TEST_HOOKS
    s_test_cloud.session_close_count++;
    ai_service_copy_text(s_test_cloud.last_close_reason,
                         sizeof(s_test_cloud.last_close_reason),
                         reason);
    return s_test_session_close_ret;
#else
    if (s_ai.client == NULL) {
        return ESP_OK;
    }
    return ws_client_send_session_close(s_ai.client, session_id, reason);
#endif
}

static esp_err_t send_session_id_mismatch_current(void)
{
    char session_id[CLOUD_PROTOCOL_ID_MAX_LEN];

    ai_service_copy_session_id(session_id, sizeof(session_id));
    if (session_id[0] == '\0') {
        return ESP_OK;
    }

#ifdef AI_SERVICE_TEST_HOOKS
    s_test_cloud.error_send_count++;
    ai_service_copy_text(s_test_cloud.last_error_code,
                         sizeof(s_test_cloud.last_error_code),
                         AI_SERVICE_SESSION_MISMATCH_CODE);
    ai_service_copy_text(s_test_cloud.last_error_scope,
                         sizeof(s_test_cloud.last_error_scope),
                         "session");
    ai_service_copy_text(s_test_cloud.last_error_session_id,
                         sizeof(s_test_cloud.last_error_session_id),
                         session_id);
    return ESP_OK;
#else
    if (s_ai.client == NULL) {
        return ESP_OK;
    }
    return ws_client_send_error(s_ai.client,
                                AI_SERVICE_SESSION_MISMATCH_CODE,
                                "session_id does not match active session",
                                false,
                                "session",
                                session_id,
                                NULL);
#endif
}

static esp_err_t reset_input_stream_current(void)
{
#ifdef AI_SERVICE_TEST_HOOKS
    return s_test_stream_reset_ret;
#else
    return sr_service_stream_reset();
#endif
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

static bool is_reconnect_error(esp_err_t ret)
{
    return ret == ESP_ERR_INVALID_STATE || ret == ESP_FAIL;
}

static bool is_reconnect_result(const ws_client_result_t *result)
{
    return result->type == WS_CLIENT_RESULT_TRANSPORT_CLOSED ||
           result->type == WS_CLIENT_RESULT_TRANSPORT_ERROR;
}

static esp_err_t result_error_or_fail(const ws_client_result_t *result)
{
    if (is_reconnect_result(result)) {
        return AI_SERVICE_RECONNECT_REQUIRED;
    }
    return result->error == ESP_OK ? ESP_FAIL : result->error;
}

static void cleanup_session_state(void)
{
    set_input_audio_gate(false);
    set_rx_enabled(false);
    stop_audio_playback_best_effort();
    ai_service_begin_cancel();
    ai_service_clear_turn_reply();
    ai_service_cleanup_runtime();
}

static void handle_cloud_failure(const char *message, esp_err_t ret)
{
    handle_cloud_failure_with_reason(message, ret, "protocol_error");
}

static void handle_cloud_failure_with_reason(const char *message,
                                             esp_err_t ret,
                                             const char *close_reason)
{
    set_input_audio_gate(false);
    stop_audio_playback_best_effort();
    if (ai_service_session_is_open()) {
        (void)send_session_close_current(close_reason);
    }
    if (ai_service_can_report_flow_error()) {
        ai_service_set_error(message, ret == ESP_OK ? ESP_FAIL : ret);
    }
    ai_service_cleanup_runtime();
}

static bool is_normal_remote_close_reason(const char *reason)
{
    return strcmp(reason, "input_audio_idle_timeout") == 0 ||
           strcmp(reason, "no_voice_timeout") == 0 ||
           strcmp(reason, "client_request") == 0 ||
           strcmp(reason, "server_shutdown") == 0 ||
           strcmp(reason, "server_message_timeout") == 0;
}

static esp_err_t finish_remote_session_close(const char *reason)
{
    ESP_LOGI(TAG, "remote session_close reason=%s", reason != NULL ? reason : "");
    if (reason != NULL && !is_normal_remote_close_reason(reason)) {
        ESP_LOGW(TAG, "remote session_close uses non-normal reason=%s", reason);
    }
    cleanup_session_state();
    ai_service_set_state(AI_SERVICE_STATE_IDLE, false, ESP_OK, "", AI_SERVICE_EVENT_DONE);
    return AI_SERVICE_FLOW_DONE;
}

static esp_err_t report_session_close_mismatch(const ws_client_result_t *result)
{
    esp_err_t ret;

    ESP_LOGW(TAG, "session_close session mismatch: received=%s", result->session_id);
    ret = send_session_id_mismatch_current();
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "send session_id_mismatch failed: %s", esp_err_to_name(ret));
    }
    return ESP_OK;
}

static bool has_explicit_wrong_session(const ws_client_result_t *result)
{
    return result->session_id[0] != '\0' && !session_matches_required(result);
}

static esp_err_t report_cloud_error_session_id_mismatch(const ws_client_result_t *result)
{
    esp_err_t ret;

    ESP_LOGW(TAG,
             "cloud error session mismatch: code=%s received=%s",
             result->code,
             result->session_id);
    ret = send_session_id_mismatch_current();
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "send session_id_mismatch failed: %s", esp_err_to_name(ret));
    }
    return ESP_OK;
}

static bool recover_server_busy(const ws_client_result_t *result)
{
    if (strcmp(result->code, "server_busy") != 0 ||
        !result->retryable ||
        strcmp(result->scope, "session") != 0) {
        return false;
    }
    if (!session_matches_optional(result)) {
        return false;
    }

    ESP_LOGW(TAG, "server busy session=%s message=%s", result->session_id, result->message);
    ai_service_set_state(AI_SERVICE_STATE_LISTENING,
                         true,
                         ESP_OK,
                         result->message[0] != '\0' ? result->message : "AI Busy",
                         AI_SERVICE_EVENT_LISTENING);
    return true;
}

static bool recover_retryable_turn_error(const ws_client_result_t *result)
{
    if (!result->retryable || strcmp(result->scope, "turn") != 0) {
        return false;
    }
    if (!session_matches_required(result)) {
        return false;
    }
    if (result->turn_id[0] != '\0' && !turn_matches_required(result)) {
        return false;
    }

    ESP_LOGW(TAG,
             "retryable turn error code=%s session=%s turn=%s message=%s",
             result->code,
             result->session_id,
             result->turn_id,
             result->message);
    stop_audio_playback_best_effort();
    ai_service_clear_turn_reply();
    ai_service_set_state(AI_SERVICE_STATE_LISTENING,
                         true,
                         ESP_OK,
                         result->message[0] != '\0' ? result->message : "AI Failed",
                         AI_SERVICE_EVENT_LISTENING);
    return true;
}

static esp_err_t handle_turn_new(const ws_client_result_t *result)
{
    if (!session_matches_required(result) || result->turn_id[0] == '\0') {
        ESP_LOGI(TAG,
                 "drop stale turn_new session=%s turn=%s",
                 result->session_id,
                 result->turn_id);
        return ESP_OK;
    }

    ESP_LOGI(TAG,
             "turn_new session=%s turn=%s text=%s",
             result->session_id,
             result->turn_id,
             result->text);
    stop_audio_playback_best_effort();
    ai_service_set_active_turn(result->turn_id);
    ai_service_set_state(AI_SERVICE_STATE_THINKING,
                         true,
                         ESP_OK,
                         result->text[0] != '\0' ? result->text : "Thinking...",
                         AI_SERVICE_EVENT_THINKING);
    return ESP_OK;
}

static esp_err_t handle_output_text(const ws_client_result_t *result)
{
    if (!session_matches_required(result) || !turn_matches_required(result)) {
        ESP_LOGI(TAG,
                 "drop stale output_text session=%s turn=%s",
                 result->session_id,
                 result->turn_id);
        return ESP_OK;
    }
    if (result->text[0] == '\0') {
        return ESP_OK;
    }

    ESP_LOGI(TAG,
             "output_text session=%s turn=%s text=%s",
             result->session_id,
             result->turn_id,
             result->text);
    ai_service_update_reply_text(result->text);
    return ESP_OK;
}

static esp_err_t handle_turn_done(const ws_client_result_t *result)
{
    if (!session_matches_required(result) || !turn_matches_required(result)) {
        ESP_LOGI(TAG,
                 "drop stale turn_done session=%s turn=%s",
                 result->session_id,
                 result->turn_id);
        return ESP_OK;
    }

    ESP_LOGI(TAG, "turn_done session=%s turn=%s", result->session_id, result->turn_id);
    stop_audio_playback_best_effort();
    ai_service_clear_turn_reply();
    ai_service_set_listening_state();
    return ESP_OK;
}

static esp_err_t send_wake_start_and_open_gate(void)
{
    if (!ai_service_session_is_open()) {
        ai_service_lock();
        if (s_ai.session_starting) {
            s_ai.pending_wake = true;
        }
        ai_service_unlock();
        return ESP_OK;
    }

    if (input_audio_gate_active()) {
        ESP_LOGI(TAG, "drop wake word: input audio gate already open");
        return ESP_OK;
    }

    esp_err_t ret = send_wake_start_current();
    if (ret != ESP_OK) {
        set_input_audio_gate(false);
        handle_cloud_failure(is_reconnect_error(ret) ? "Disconnected" : "AI Error",
                             is_reconnect_error(ret) ? ESP_ERR_INVALID_STATE : ret);
        return AI_SERVICE_FLOW_DONE;
    }

    ret = reset_input_stream_current();
    if (ret != ESP_OK) {
        set_input_audio_gate(false);
        handle_cloud_failure_with_reason("AI Error", ret, AI_SERVICE_CLIENT_INTERNAL_REASON);
        return AI_SERVICE_FLOW_DONE;
    }

    set_input_audio_gate(true);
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
        handle_end_with_reason(AI_SERVICE_CLIENT_CLOSE_REASON);
        ai_service_free_command(&cmd);
        return AI_SERVICE_FLOW_DONE;
    }

    if (cmd.type == AI_CMD_SR_EVENT) {
        handle_sr_event(cmd.sr_event);
        ai_service_free_command(&cmd);
        return ESP_OK;
    }

    ai_service_free_command(&cmd);
    return ESP_OK;
}

static void finish_submit_result(esp_err_t ret)
{
    if (ret == ESP_OK || ret == AI_SERVICE_FLOW_DONE) {
        return;
    }

    handle_cloud_failure(ret == AI_SERVICE_RECONNECT_REQUIRED ? "Disconnected" : "AI Error",
                         ret == AI_SERVICE_RECONNECT_REQUIRED ? ESP_ERR_INVALID_STATE : ret);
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

#ifndef AI_SERVICE_TEST_HOOKS
    if (!network_service_is_connected()) {
        ai_service_set_error("Network Offline", ESP_ERR_INVALID_STATE);
        return;
    }
#endif

    if (ai_service_session_is_open() && s_ai.client != NULL) {
        ESP_LOGI(TAG, "AI start session ignored: already open");
        return;
    }

    ai_service_cleanup_runtime();

    uint32_t generation = 0;
    ai_service_begin_session(&generation);

    ws_client_config_t ws_config;
    ws_client_result_t result;
    ws_client_config_init_defaults(&ws_config);
    ws_config.uri = s_ai.cloud_uri;
    ws_config.device_id = s_ai.device_id;
    ws_config.output_audio_config.gain_db = AI_SERVICE_OUTPUT_GAIN_DB;

    esp_err_t ret = ws_client_create(&s_ai.client, &ws_config);
    if (ret != ESP_OK) {
        ai_service_set_error("AI Error", ret);
        ai_service_cleanup_runtime();
        return;
    }

    ret = ws_client_connect(s_ai.client, &result);
    if (ret != ESP_OK ||
        result.type != WS_CLIENT_RESULT_SESSION_START_ACK ||
        !result.accepted ||
        result.session_id[0] == '\0') {
        ESP_LOGW(TAG,
                 "session_start failed ret=%s type=%d err=%s code=%s message=%s",
                 esp_err_to_name(ret),
                 (int)result.type,
                 esp_err_to_name(result.error),
                 result.code,
                 result.message);
        ai_service_set_error(result.message[0] != '\0' ? result.message : "AI Error",
                             ret != ESP_OK ? ret : ESP_FAIL);
        ai_service_cleanup_runtime();
        return;
    }

    if (!ai_service_is_current_active(generation)) {
        ai_service_cleanup_runtime();
        return;
    }

    ai_service_mark_session_active(result.session_id);
    set_rx_enabled(true);
    ai_service_set_listening_state();

    bool pending_wake = false;
    ai_service_lock();
    pending_wake = s_ai.pending_wake;
    s_ai.pending_wake = false;
    ai_service_unlock();
    if (pending_wake) {
        finish_submit_result(send_wake_start_and_open_gate());
    }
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
        finish_submit_result(send_wake_start_and_open_gate());
        break;
    case SR_SERVICE_EVENT_ERROR:
        ai_service_set_error("SR Error", ESP_FAIL);
        break;
    default:
        break;
    }
}

static esp_err_t handle_cancel(void)
{
    if (!ai_service_session_is_open()) {
        ai_service_set_state(AI_SERVICE_STATE_IDLE, false, ESP_OK, "", AI_SERVICE_EVENT_DONE);
        return ESP_OK;
    }

    drain_pending_commands();
    stop_audio_playback_best_effort();
    ai_service_clear_turn_reply();
    ai_service_set_listening_state();
    return ESP_OK;
}

static void handle_end_with_reason(const char *reason)
{
    ai_service_begin_cancel();
    ai_service_drain_pending_sr_events();
    stop_audio_playback_best_effort();
    set_input_audio_gate(false);
    (void)send_session_close_current(reason != NULL ? reason : AI_SERVICE_CLIENT_CLOSE_REASON);
    ai_service_cleanup_runtime();
    ai_service_set_state(AI_SERVICE_STATE_IDLE, false, ESP_OK, "", AI_SERVICE_EVENT_DONE);
}

static bool worker_has_session_client(void)
{
    ai_service_snapshot_t snap;

    ai_service_get_snapshot(&snap);
    return snap.session_open && s_ai.client != NULL;
}

static esp_err_t process_cloud_result(const ws_client_result_t *result)
{
    esp_err_t ret;

    switch (result->type) {
    case WS_CLIENT_RESULT_TIMEOUT:
    case WS_CLIENT_RESULT_SESSION_START_ACK:
        return ESP_OK;

    case WS_CLIENT_RESULT_TURN_NEW:
        return handle_turn_new(result);

    case WS_CLIENT_RESULT_OUTPUT_TEXT:
        return handle_output_text(result);

    case WS_CLIENT_RESULT_TURN_DONE:
        return handle_turn_done(result);

    case WS_CLIENT_RESULT_STREAM_DATA:
        ret = apply_stream_data_if_current(result);
        if (ret != ESP_OK && ret != AI_SERVICE_FLOW_DONE) {
            handle_cloud_failure("AI Error", ret);
        }
        return ret;

    case WS_CLIENT_RESULT_CLOUD_ERROR:
        if (has_explicit_wrong_session(result)) {
            return report_cloud_error_session_id_mismatch(result);
        }
        if (recover_server_busy(result)) {
            return ESP_OK;
        }
        if (recover_retryable_turn_error(result)) {
            return ESP_OK;
        }
        handle_cloud_failure(result->message[0] != '\0' ? result->message : "AI Error",
                             result->error == ESP_OK ? ESP_FAIL : result->error);
        return AI_SERVICE_FLOW_DONE;

    case WS_CLIENT_RESULT_SESSION_CLOSE:
        if (!session_matches_required(result)) {
            return report_session_close_mismatch(result);
        }
        if (result->reason[0] == '\0') {
            ESP_LOGW(TAG, "remote session_close missing reason");
            handle_cloud_failure("AI Error", ESP_ERR_INVALID_RESPONSE);
            return AI_SERVICE_FLOW_DONE;
        }
        return finish_remote_session_close(result->reason);

    default:
        ret = result_error_or_fail(result);
        handle_cloud_failure(ret == AI_SERVICE_RECONNECT_REQUIRED ? "Disconnected" : "AI Error",
                             ret == AI_SERVICE_RECONNECT_REQUIRED ? ESP_ERR_INVALID_STATE : ret);
        return ret;
    }
}

static void handle_server_message_timeout(void)
{
    ai_service_snapshot_t snap;

    ai_service_get_snapshot(&snap);
    if (!snap.session_open) {
        return;
    }

    ESP_LOGW(TAG,
             "AI server message timeout: state=%d reason=%s",
             (int)snap.state,
             AI_SERVICE_MESSAGE_TIMEOUT_REASON);

    ai_service_begin_cancel();
    stop_audio_playback_best_effort();
    set_input_audio_gate(false);
    (void)send_session_close_current(AI_SERVICE_MESSAGE_TIMEOUT_REASON);
    ai_service_cleanup_runtime();

    ai_service_drain_pending_sr_events();
    ai_service_set_state(AI_SERVICE_STATE_IDLE, false, ESP_OK, "AI Ready", AI_SERVICE_EVENT_DONE);
}

void ai_service_worker_handle_command(ai_command_t *cmd)
{
    switch (cmd->type) {
    case AI_CMD_START_SESSION:
        handle_start_session();
        break;
    case AI_CMD_SR_EVENT:
        handle_sr_event(cmd->sr_event);
        break;
    case AI_CMD_CANCEL:
        handle_cancel();
        break;
    case AI_CMD_END:
        handle_end_with_reason(AI_SERVICE_CLIENT_CLOSE_REASON);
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
    if (!ai_service_session_is_open() &&
        s_ai.client == NULL &&
        s_playback_token == AUDIO_SERVICE_TOKEN_NONE &&
        !input_audio_gate_active()) {
        drain_pending_commands();
        return;
    }

    drain_pending_commands();
    ai_service_begin_cancel();
    stop_audio_playback_best_effort();
    set_input_audio_gate(false);
    (void)send_session_close_current(AI_SERVICE_CLIENT_CLOSE_REASON);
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

        if (input_audio_gate_active()) {
            size_t read_size = 0;
            esp_err_t ret = sr_service_stream_read(stream_buf, sizeof(stream_buf), &read_size);
            if (ret != ESP_OK) {
                handle_cloud_failure("AI Error", ret);
                continue;
            }
            if (read_size > 0) {
#ifdef AI_SERVICE_TEST_HOOKS
                s_test_cloud.binary_send_count++;
#endif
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
    int64_t last_server_message_ms = 0;

    while (true) {
        if (!rx_should_run()) {
            set_rx_receiving(false);
            last_server_message_ms = 0;
            (void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
            continue;
        }

        if (last_server_message_ms == 0) {
            last_server_message_ms = ai_service_now_ms();
        }

        ws_client_result_t result;
        set_rx_receiving(true);
        esp_err_t ret = ws_client_recv_next_timeout(s_ai.client,
                                                    &result,
                                                    AI_SERVICE_RECV_POLL_TIMEOUT_MS);
        set_rx_receiving(false);

        int64_t now_ms = ai_service_now_ms();
        if (!rx_should_run()) {
            last_server_message_ms = 0;
            continue;
        }

        if (ret != ESP_OK) {
            handle_cloud_failure("Disconnected",
                                 is_reconnect_error(ret) ? ESP_ERR_INVALID_STATE : ret);
            last_server_message_ms = 0;
            continue;
        }

        if (result.type != WS_CLIENT_RESULT_TIMEOUT) {
            last_server_message_ms = now_ms;
            ret = process_cloud_result(&result);
            if (ret != ESP_OK && ret != AI_SERVICE_FLOW_DONE) {
                last_server_message_ms = 0;
            }
            continue;
        }

        ESP_LOGW(TAG, "ws recv timeout; session remains active");
        if (now_ms - last_server_message_ms >= (int64_t)s_ai.server_message_timeout_ms) {
            handle_server_message_timeout();
            last_server_message_ms = 0;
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
    memset(&s_test_cloud, 0, sizeof(s_test_cloud));
    s_test_wake_start_ret = ESP_OK;
    s_test_stream_reset_ret = ESP_OK;
    s_test_session_close_ret = ESP_OK;
    s_playback_token = AUDIO_SERVICE_TOKEN_NONE;
    ai_service_test_ensure_lock();
    s_ai.initialized = true;
    s_ai.run_enabled = true;
    s_ai.server_message_timeout_ms = AI_SERVICE_DEFAULT_SERVER_MESSAGE_TIMEOUT_MS;
    s_ai.snapshot.state = AI_SERVICE_STATE_IDLE;
    s_ai.snapshot.last_error = ESP_OK;
}

void ai_service_test_prepare_open_session(const char *session_id)
{
    ai_service_test_ensure_lock();

    ai_service_lock();
    s_ai.generation = 1;
    s_ai.snapshot.session_open = true;
    s_ai.snapshot.state = AI_SERVICE_STATE_LISTENING;
    s_ai.snapshot.last_error = ESP_OK;
    s_ai.snapshot.reply_pcm_len = 0;
    s_ai.session_starting = false;
    ai_service_copy_text(s_ai.snapshot.session_id,
                         sizeof(s_ai.snapshot.session_id),
                         session_id);
    s_ai.snapshot.turn_id[0] = '\0';
    ai_service_copy_text(s_ai.snapshot.last_message,
                         sizeof(s_ai.snapshot.last_message),
                         "Listening...");
    ai_service_unlock();
}

void ai_service_test_prepare_active_turn(const char *session_id, const char *turn_id)
{
    ai_service_test_prepare_open_session(session_id);
    ai_service_set_active_turn(turn_id);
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

void ai_service_test_handle_sr_event(sr_service_event_t event)
{
    handle_sr_event(event);
}

void ai_service_test_trigger_server_message_timeout(void)
{
    handle_server_message_timeout();
}

void ai_service_test_get_playback_stats(ai_service_test_playback_stats_t *out)
{
    if (out == NULL) {
        return;
    }
    *out = s_test_playback;
}

void ai_service_test_get_cloud_stats(ai_service_test_cloud_stats_t *out)
{
    if (out == NULL) {
        return;
    }
    *out = s_test_cloud;
}

void ai_service_test_get_input_gate(bool *out)
{
    if (out == NULL) {
        return;
    }
    *out = input_audio_gate_active();
}

void ai_service_test_set_input_gate(bool open)
{
    set_input_audio_gate(open);
}

void ai_service_test_set_wake_start_result(esp_err_t ret)
{
    s_test_wake_start_ret = ret;
}

void ai_service_test_set_stream_reset_result(esp_err_t ret)
{
    s_test_stream_reset_ret = ret;
}

void ai_service_test_set_session_close_result(esp_err_t ret)
{
    s_test_session_close_ret = ret;
}
#endif
