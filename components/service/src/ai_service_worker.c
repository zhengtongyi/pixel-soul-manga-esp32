#include "ai_service_worker.h"

#include "audio_service.h"
#include "esp_log.h"
#include "network_service.h"

#include <string.h>

#ifndef AI_SERVICE_OUTPUT_GAIN_DB
#define AI_SERVICE_OUTPUT_GAIN_DB 6
#endif

#define AI_SERVICE_PLAYBACK_WRITE_TIMEOUT_MS 5000U

static const char *TAG = "ai_service_worker";

static bool session_matches_optional(const ws_client_result_t *result)
{
    return result->session_id[0] == '\0' ||
           strcmp(result->session_id, s_ai.snapshot.session_id) == 0;
}

static bool session_matches_required(const ws_client_result_t *result)
{
    return result->session_id[0] != '\0' &&
           strcmp(result->session_id, s_ai.snapshot.session_id) == 0;
}

static bool turn_matches_required(const ws_client_result_t *result)
{
    return result->turn_id[0] != '\0' &&
           s_ai.snapshot.turn_id[0] != '\0' &&
           strcmp(result->turn_id, s_ai.snapshot.turn_id) == 0;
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
    esp_err_t ret = audio_service_stop_output(AUDIO_OUTPUT_OWNER_AI);
    if (ret != ESP_OK && ret != ESP_ERR_INVALID_STATE) {
        ESP_LOGW(TAG, "stop playback failed: %s", esp_err_to_name(ret));
    }
}

static void fill_playback_config(audio_output_config_t *out,
                                 const cloud_audio_stream_config_t *in)
{
    *out = (audio_output_config_t){
        .owner = AUDIO_OUTPUT_OWNER_AI,
        .sample_rate_hz = in != NULL && in->sample_rate > 0 ?
            (uint32_t)in->sample_rate : AUDIO_SERVICE_DEFAULT_SAMPLE_RATE_HZ,
        .channel_count = in != NULL && in->channels > 0 ?
            (uint8_t)in->channels : AUDIO_SERVICE_DEFAULT_CHANNEL_COUNT,
        .bits_per_sample = in != NULL && in->bits_per_sample > 0 ?
            (uint8_t)in->bits_per_sample : AUDIO_SERVICE_DEFAULT_BITS_PER_SAMPLE,
        .volume = AUDIO_SERVICE_DEFAULT_VOLUME,
    };
}

static esp_err_t play_audio_chunk(const ws_client_result_t *result)
{
    audio_output_config_t playback_config;

    if (result->pcm == NULL || result->pcm_len == 0) {
        return ESP_OK;
    }

    fill_playback_config(&playback_config, &result->audio_config);

    esp_err_t ret = audio_service_start_output(&playback_config);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "start playback failed: %s", esp_err_to_name(ret));
        return ret;
    }

    int written = audio_service_write_output(result->pcm,
                                             result->pcm_len,
                                             AI_SERVICE_PLAYBACK_WRITE_TIMEOUT_MS);
    if (written < 0 || (size_t)written != result->pcm_len) {
        ESP_LOGW(TAG,
                 "write playback failed: written=%d expected=%u",
                 written,
                 (unsigned)result->pcm_len);
        stop_audio_playback_best_effort();
        return ESP_FAIL;
    }

    ret = audio_service_stop_output(AUDIO_OUTPUT_OWNER_AI);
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

    ai_service_lock();
    bool current = s_ai.snapshot.active &&
                   s_ai.generation == generation &&
                   (require_turn ? session_matches_required(result) : session_matches_optional(result)) &&
                   (!require_turn || turn_matches_required(result));
    if (current) {
        s_ai.snapshot.state = AI_SERVICE_STATE_SPEAKING;
        s_ai.snapshot.last_error = ESP_OK;
        s_ai.snapshot.reply_pcm_len = result->pcm_len;
        s_ai.snapshot.updated_at_ms = ai_service_now_ms();
        ai_service_copy_text(s_ai.snapshot.last_message,
                             sizeof(s_ai.snapshot.last_message),
                             result->text);
    }
    ai_service_unlock();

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
    ai_service_notify_event(AI_SERVICE_EVENT_SPEAKING);
    ai_service_notify_event(AI_SERVICE_EVENT_REPLY_TEXT);

    esp_err_t ret = play_audio_chunk(result);
    if (ret != ESP_OK) {
        ai_service_set_error("AI Error", ret);
        return ret;
    }

    return ESP_OK;
}

static void map_cloud_error(const ws_client_result_t *result)
{
    if (strcmp(result->code, "voice_pipeline_busy") == 0) {
        ai_service_set_error("AI Busy", ESP_FAIL);
        return;
    }
    ai_service_set_error("AI Error", result->error == ESP_OK ? ESP_FAIL : result->error);
}

static bool is_reconnect_result(const ws_client_result_t *result)
{
    return result->type == WS_CLIENT_RESULT_DISCONNECT ||
           result->type == WS_CLIENT_RESULT_TRANSPORT_CLOSED ||
           result->type == WS_CLIENT_RESULT_TRANSPORT_ERROR;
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

static esp_err_t handle_cancel(void);
static void handle_end(void);

static esp_err_t consume_pending_control(void)
{
    ai_command_t cmd = {0};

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
        handle_end();
        ai_service_free_command(&cmd);
        return AI_SERVICE_FLOW_DONE;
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

        ret = ws_client_recv_next(s_ai.client, &result);
        if (ret != ESP_OK) {
            return is_reconnect_error(ret) ? AI_SERVICE_RECONNECT_REQUIRED : ret;
        }

        switch (result.type) {
        case WS_CLIENT_RESULT_HELLO_ACK:
            return session_matches_optional(&result) ? ESP_OK : ESP_FAIL;
        case WS_CLIENT_RESULT_EVENT:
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
        case WS_CLIENT_RESULT_CLOUD_ERROR:
            map_cloud_error(&result);
            return ESP_FAIL;
        default:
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
    int64_t deadline = ai_service_now_ms() + (int64_t)s_ai.thinking_timeout_ms;
    bool hello_ack_seen = false;

    while (ai_service_now_ms() < deadline) {
        ws_client_result_t result;

        esp_err_t ret = consume_pending_control();
        if (ret != ESP_OK) {
            return ret;
        }

        ret = ws_client_recv_next(s_ai.client, &result);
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
            if (hello_ack_seen && session_event_matches_optional(&result, "wake_done")) {
                ESP_LOGI(TAG, "wake greeting done session=%s", result.session_id);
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
        case WS_CLIENT_RESULT_CLOUD_ERROR:
            map_cloud_error(&result);
            return ESP_FAIL;
        default:
            return result_error_or_fail(&result);
        }
    }

    return ESP_ERR_TIMEOUT;
}

static esp_err_t wait_for_audio_reply(uint32_t generation)
{
    int64_t deadline = ai_service_now_ms() + s_ai.thinking_timeout_ms;

    while (ai_service_now_ms() < deadline) {
        ws_client_result_t result;

        esp_err_t ret = consume_pending_control();
        if (ret != ESP_OK) {
            return ret;
        }

        ret = ws_client_recv_next(s_ai.client, &result);
        if (ret != ESP_OK) {
            return is_reconnect_error(ret) ? AI_SERVICE_RECONNECT_REQUIRED : ret;
        }

        switch (result.type) {
        case WS_CLIENT_RESULT_TIMEOUT:
        case WS_CLIENT_RESULT_HELLO_ACK:
            break;
        case WS_CLIENT_RESULT_EVENT:
            if (current_turn_event_matches(&result, "turn_done")) {
                ESP_LOGI(TAG,
                         "audio turn done session=%s turn=%s",
                         result.session_id,
                         result.turn_id);
                return ESP_OK;
            }
            break;
        case WS_CLIENT_RESULT_AUDIO_CHUNK: {
            bool applied = false;
            ret = apply_audio_chunk_if_current(&result, generation, true, &applied);
            if (ret != ESP_OK) {
                return ret;
            }
            /* 多段 TTS 继续消费后续 audio_chunk，直到 Cloud 明确发送 turn_done。 */
            break;
        }
        case WS_CLIENT_RESULT_CLOUD_ERROR:
            map_cloud_error(&result);
            return ESP_FAIL;
        default:
            return result_error_or_fail(&result);
        }
    }

    return ESP_ERR_TIMEOUT;
}

static esp_err_t connect_hello_once(uint32_t generation, bool cold_start_warmup)
{
    ws_client_config_t ws_config;
    ws_client_result_t result;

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

    ret = ws_client_send_hello(s_ai.client, s_ai.snapshot.session_id, cold_start_warmup);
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

    ai_service_lock();
    ++s_ai.generation;
    generation = s_ai.generation;
    s_ai.snapshot.turn_id[0] = '\0';
    s_ai.snapshot.reply_pcm_len = 0;
    ai_service_unlock();

    stop_audio_playback_best_effort();
    ai_service_set_connecting_state();
    esp_err_t ret = connect_hello_with_retries(generation, false, false);
    if (ret == ESP_OK) {
        ai_service_set_listening_state();
        return ESP_OK;
    }
    if (ret == AI_SERVICE_FLOW_DONE) {
        return ret;
    }

    ai_service_set_error("Disconnected",
                         ret == AI_SERVICE_RECONNECT_REQUIRED ? ESP_ERR_INVALID_STATE : ret);
    ai_service_cleanup_runtime();
    return ret;
}

static void handle_activate(void)
{
    if (s_ai.cloud_uri[0] == '\0') {
        ai_service_set_error("AI Not Configured", ESP_ERR_INVALID_STATE);
        return;
    }

    if (!network_service_is_connected()) {
        ai_service_set_error("Network Offline", ESP_ERR_INVALID_STATE);
        return;
    }

    if (s_ai.snapshot.active && s_ai.client != NULL) {
        ESP_LOGI(TAG, "AI activate ignored: already active state=%d", (int)s_ai.snapshot.state);
        return;
    }

    ai_service_cleanup_runtime();

    ai_service_lock();
    ++s_ai.generation;
    uint32_t generation = s_ai.generation;
    s_ai.snapshot.active = true;
    s_ai.snapshot.state = AI_SERVICE_STATE_IDLE;
    s_ai.snapshot.last_error = ESP_OK;
    s_ai.snapshot.reply_pcm_len = 0;
    s_ai.snapshot.turn_id[0] = '\0';
    ai_service_make_session_id();
    ai_service_copy_text(s_ai.snapshot.last_message,
                         sizeof(s_ai.snapshot.last_message),
                         "AI IDLE");
    s_ai.snapshot.updated_at_ms = ai_service_now_ms();
    ai_service_unlock();
    ai_service_notify_event(AI_SERVICE_EVENT_IDLE);

    esp_err_t ret = connect_hello_with_retries(generation, true, true);
    if (ret != ESP_OK) {
        if (ret == AI_SERVICE_FLOW_DONE) {
            return;
        }
        if (s_ai.snapshot.state != AI_SERVICE_STATE_ERROR &&
            s_ai.snapshot.active) {
            ai_service_set_error(ret == ESP_ERR_TIMEOUT ? "Timeout" :
                                 ret == AI_SERVICE_RECONNECT_REQUIRED ? "Disconnected" : "AI Error",
                                 ret == AI_SERVICE_RECONNECT_REQUIRED ? ESP_ERR_INVALID_STATE : ret);
        }
        ai_service_cleanup_runtime();
        return;
    }

    vTaskDelay(pdMS_TO_TICKS(AI_SERVICE_WAKE_TAIL_GUARD_MS));

    ai_service_lock();
    bool current = s_ai.snapshot.active &&
                   s_ai.generation == generation &&
                   s_ai.client != NULL;
    ai_service_unlock();
    if (current) {
        ai_service_set_listening_state();
    }
}

static esp_err_t send_current_audio_turn_and_wait(const void *pcm,
                                                  size_t pcm_len,
                                                  uint32_t duration_ms,
                                                  uint32_t generation)
{
    cloud_audio_stream_config_t audio_config;
    cloud_protocol_default_audio_config(&audio_config);

    esp_err_t ret = ws_client_send_audio_turn(s_ai.client,
                                              s_ai.snapshot.session_id,
                                              s_ai.snapshot.turn_id,
                                              &audio_config,
                                              pcm,
                                              pcm_len,
                                              duration_ms);
    if (ret != ESP_OK) {
        return is_reconnect_error(ret) ? AI_SERVICE_RECONNECT_REQUIRED : ret;
    }

    return wait_for_audio_reply(generation);
}

static void finish_audio_turn_result(esp_err_t ret)
{
    if (ret == ESP_OK) {
        ai_service_set_listening_state();
        return;
    }

    if (ret == AI_SERVICE_FLOW_DONE) {
        return;
    }

    if (ret == AI_SERVICE_RECONNECT_REQUIRED) {
        (void)reconnect_to_listening();
        return;
    }

    if (s_ai.snapshot.state != AI_SERVICE_STATE_ERROR &&
        s_ai.snapshot.active) {
        ai_service_set_error(ret == ESP_ERR_TIMEOUT ? "Timeout" : "AI Error", ret);
    }
    ai_service_cleanup_runtime();
}

static void handle_submit_pcm_turn(ai_command_t *cmd)
{
    if (!s_ai.snapshot.active ||
        s_ai.client == NULL ||
        s_ai.snapshot.state != AI_SERVICE_STATE_LISTENING) {
        ESP_LOGW(TAG,
                 "drop PCM turn: active=%d client=%d state=%d",
                 s_ai.snapshot.active ? 1 : 0,
                 s_ai.client != NULL ? 1 : 0,
                 (int)s_ai.snapshot.state);
        return;
    }

    uint32_t generation;
    ai_service_begin_audio_turn("Thinking...", &generation);
    esp_err_t ret = send_current_audio_turn_and_wait(cmd->pcm,
                                                     cmd->pcm_len,
                                                     cmd->duration_ms,
                                                     generation);
    finish_audio_turn_result(ret);
}

static esp_err_t handle_cancel(void)
{
    esp_err_t ret = ESP_OK;

    if (!s_ai.snapshot.active) {
        ai_service_set_state(AI_SERVICE_STATE_IDLE, false, ESP_OK, "", AI_SERVICE_EVENT_DONE);
        return ESP_OK;
    }

    ++s_ai.generation;
    stop_audio_playback_best_effort();
    if (s_ai.client != NULL && s_ai.snapshot.turn_id[0] != '\0') {
        ret = ws_client_cancel_turn(s_ai.client,
                                    s_ai.snapshot.session_id,
                                    s_ai.snapshot.turn_id,
                                    "user_cancel");
    }

    ai_service_lock();
    s_ai.snapshot.turn_id[0] = '\0';
    s_ai.snapshot.reply_pcm_len = 0;
    ai_service_unlock();

    if (ret != ESP_OK && is_reconnect_error(ret)) {
        return reconnect_to_listening();
    }

    ai_service_set_listening_state();
    return ESP_OK;
}

static void handle_end(void)
{
    ++s_ai.generation;
    stop_audio_playback_best_effort();
    if (s_ai.client != NULL && s_ai.snapshot.session_id[0] != '\0') {
        (void)ws_client_end_session(s_ai.client, s_ai.snapshot.session_id);
    }
    ai_service_cleanup_runtime();
    ai_service_set_state(AI_SERVICE_STATE_IDLE, false, ESP_OK, "", AI_SERVICE_EVENT_DONE);
}

void ai_service_worker_handle_command(ai_command_t *cmd)
{
    switch (cmd->type) {
    case AI_CMD_ACTIVATE:
        handle_activate();
        break;
    case AI_CMD_SUBMIT_PCM_TURN:
        handle_submit_pcm_turn(cmd);
        break;
    case AI_CMD_CANCEL:
        handle_cancel();
        break;
    case AI_CMD_END:
        handle_end();
        break;
    default:
        break;
    }

    ai_service_free_command(cmd);
}

void ai_service_worker_task(void *arg)
{
    (void)arg;

    while (true) {
        ai_command_t cmd = {0};

        if (xQueueReceive(s_ai.queue, &cmd, pdMS_TO_TICKS(AI_SERVICE_QUEUE_WAIT_MS)) != pdTRUE) {
            continue;
        }

        ai_service_worker_handle_command(&cmd);
    }
}
