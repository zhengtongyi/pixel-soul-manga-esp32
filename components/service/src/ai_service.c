#include "ai_service.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_log.h"
#include "esp_mac.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "audio_service.h"
#include "network_service.h"
#include "ws_client.h"

#ifndef AI_SERVICE_CLOUD_URI
/* Default local development cloud relay. Override with -DAI_SERVICE_CLOUD_URI=... when needed. */
#define AI_SERVICE_CLOUD_URI "ws://192.168.1.2:8765"
#endif

#ifndef AI_SERVICE_DEVICE_ID
#define AI_SERVICE_DEVICE_ID ""
#endif

#ifndef AI_SERVICE_OUTPUT_GAIN_DB
#define AI_SERVICE_OUTPUT_GAIN_DB 6
#endif

#define AI_SERVICE_HELLO_TIMEOUT_MS       15000U
#define AI_SERVICE_QUEUE_WAIT_MS          1000U
#define AI_SERVICE_COMMAND_QUEUE_LEN      8U
#define AI_SERVICE_WORKER_STACK_SIZE      12288U
#define AI_SERVICE_WORKER_PRIORITY        5U
#define AI_SERVICE_RECONNECT_MAX_ATTEMPTS 3U
#define AI_SERVICE_PLAYBACK_WRITE_TIMEOUT_MS 5000U
#define AI_SERVICE_FIXED_RECORD_MAX_DURATION_MS 3000U
#define AI_SERVICE_HOLD_RECORD_MAX_DURATION_MS  10000U
#define AI_SERVICE_RECORD_BUFFER_BYTES          (320U * 1024U)
#define AI_SERVICE_RECORD_CHUNK_BYTES          1024U
#define AI_SERVICE_RECORD_READ_TIMEOUT_MS      250U
#define AI_SERVICE_WAKE_TAIL_GUARD_MS          200U

#define AI_SERVICE_FLOW_DONE          ((esp_err_t)0x7101)
#define AI_SERVICE_RECONNECT_REQUIRED ((esp_err_t)0x7102)
#define AI_SERVICE_RECORD_STOPPED     ((esp_err_t)0x7103)

static const char *TAG = "ai_service";

typedef enum {
    AI_CMD_ACTIVATE = 0,
    AI_CMD_SUBMIT_PCM_TURN,
    AI_CMD_RECORD_AND_SUBMIT_TURN,
    AI_CMD_RECORD_HOLD_START,
    AI_CMD_RECORD_HOLD_STOP,
    AI_CMD_CANCEL,
    AI_CMD_END,
} ai_command_type_t;

typedef struct {
    ai_command_type_t type;
    uint8_t *pcm;
    size_t pcm_len;
    uint32_t duration_ms;
} ai_command_t;

typedef struct {
    ai_service_snapshot_t snapshot;
    char cloud_uri[WS_CLIENT_URI_MAX_LEN];
    char device_id[CLOUD_PROTOCOL_DEVICE_ID_MAX_LEN];
    ai_service_event_cb_t event_cb;
    void *event_ctx;
    QueueHandle_t queue;
    TaskHandle_t worker;
    SemaphoreHandle_t lock;
    ws_client_t *client;
    uint32_t thinking_timeout_ms;
    uint32_t session_counter;
    uint32_t turn_counter;
    uint32_t generation;
    bool initialized;
    bool started;
} ai_service_ctx_t;

static ai_service_ctx_t s_ai;

static int64_t ai_now_ms(void)
{
    return esp_timer_get_time() / 1000;
}

static void ai_lock(void)
{
    if (s_ai.lock != NULL) {
        xSemaphoreTake(s_ai.lock, portMAX_DELAY);
    }
}

static void ai_unlock(void)
{
    if (s_ai.lock != NULL) {
        xSemaphoreGive(s_ai.lock);
    }
}

static void copy_text(char *dst, size_t dst_size, const char *src)
{
    size_t len;

    if (dst == NULL || dst_size == 0) {
        return;
    }

    if (src == NULL) {
        dst[0] = '\0';
        return;
    }

    len = strlen(src);
    if (len >= dst_size) {
        len = dst_size - 1;
    }
    memcpy(dst, src, len);
    dst[len] = '\0';
}

static void notify_event(ai_service_event_t event)
{
    ai_service_event_cb_t cb = s_ai.event_cb;

    if (cb != NULL) {
        cb(event, s_ai.event_ctx);
    }
}

static void set_state(ai_service_state_t state,
                      bool active,
                      esp_err_t error,
                      const char *message,
                      ai_service_event_t event)
{
    ai_lock();
    s_ai.snapshot.state = state;
    s_ai.snapshot.active = active;
    s_ai.snapshot.last_error = error;
    s_ai.snapshot.updated_at_ms = ai_now_ms();
    if (message != NULL) {
        copy_text(s_ai.snapshot.last_message, sizeof(s_ai.snapshot.last_message), message);
    }
    ai_unlock();

    notify_event(event);
}

static void set_error(const char *message, esp_err_t error)
{
    ESP_LOGW(TAG, "AI error: %s (%s)",
             message != NULL ? message : "AI Error",
             esp_err_to_name(error));
    set_state(AI_SERVICE_STATE_ERROR,
              false,
              error == ESP_OK ? ESP_FAIL : error,
              message != NULL ? message : "AI Error",
              AI_SERVICE_EVENT_ERROR);
}

static void cleanup_runtime(void)
{
    if (s_ai.client != NULL) {
        ws_client_destroy(s_ai.client);
        s_ai.client = NULL;
    }
}

static void set_connecting_state(void)
{
    set_state(AI_SERVICE_STATE_THINKING,
              true,
              ESP_OK,
              "Connecting...",
              AI_SERVICE_EVENT_THINKING);
}

static void set_listening_state(void)
{
    set_state(AI_SERVICE_STATE_LISTENING,
              true,
              ESP_OK,
              "Listening...",
              AI_SERVICE_EVENT_LISTENING);
}

static void set_thinking_message(const char *message)
{
    set_state(AI_SERVICE_STATE_THINKING,
              true,
              ESP_OK,
              message,
              AI_SERVICE_EVENT_THINKING);
}

static void free_command(ai_command_t *cmd)
{
    if (cmd != NULL && cmd->pcm != NULL) {
        free(cmd->pcm);
        cmd->pcm = NULL;
        cmd->pcm_len = 0;
    }
}

static void make_device_id(char *out, size_t out_size, const char *configured)
{
    uint8_t mac[6] = {0};

    if (configured != NULL && configured[0] != '\0') {
        copy_text(out, out_size, configured);
        return;
    }

    if (esp_read_mac(mac, ESP_MAC_WIFI_STA) == ESP_OK) {
        (void)snprintf(out,
                       out_size,
                       "device_%02x%02x%02x%02x%02x%02x",
                       mac[0],
                       mac[1],
                       mac[2],
                       mac[3],
                       mac[4],
                       mac[5]);
        return;
    }

    copy_text(out, out_size, "device_local");
}

static void make_session_id(void)
{
    ++s_ai.session_counter;
    (void)snprintf(s_ai.snapshot.session_id,
                   sizeof(s_ai.snapshot.session_id),
                   "sess_%08" PRIx32 "_%" PRId64,
                   s_ai.session_counter,
                   ai_now_ms());
}

static void make_turn_id(void)
{
    ++s_ai.turn_counter;
    (void)snprintf(s_ai.snapshot.turn_id,
                   sizeof(s_ai.snapshot.turn_id),
                   "turn_%08" PRIx32 "_%" PRId64,
                   s_ai.turn_counter,
                   ai_now_ms());
}

static void begin_audio_turn(const char *message, uint32_t *generation)
{
    ai_lock();
    ++s_ai.generation;
    if (generation != NULL) {
        *generation = s_ai.generation;
    }
    make_turn_id();
    s_ai.snapshot.state = AI_SERVICE_STATE_THINKING;
    s_ai.snapshot.last_error = ESP_OK;
    s_ai.snapshot.reply_pcm_len = 0;
    copy_text(s_ai.snapshot.last_message,
              sizeof(s_ai.snapshot.last_message),
              message);
    s_ai.snapshot.updated_at_ms = ai_now_ms();
    ai_unlock();

    notify_event(AI_SERVICE_EVENT_THINKING);
}

static void begin_record_turn(uint32_t *generation)
{
    ai_lock();
    ++s_ai.generation;
    if (generation != NULL) {
        *generation = s_ai.generation;
    }
    make_turn_id();
    s_ai.snapshot.state = AI_SERVICE_STATE_LISTENING;
    s_ai.snapshot.last_error = ESP_OK;
    s_ai.snapshot.reply_pcm_len = 0;
    copy_text(s_ai.snapshot.last_message,
              sizeof(s_ai.snapshot.last_message),
              "Listening...");
    s_ai.snapshot.updated_at_ms = ai_now_ms();
    ai_unlock();

    notify_event(AI_SERVICE_EVENT_LISTENING);
}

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

static void stop_audio_recording_best_effort(void)
{
    esp_err_t ret = audio_service_stop_input(AUDIO_INPUT_OWNER_RECORDING);
    if (ret != ESP_OK && ret != ESP_ERR_INVALID_STATE) {
        ESP_LOGW(TAG, "stop recording failed: %s", esp_err_to_name(ret));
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
    esp_err_t ret;
    int written;

    if (result->pcm == NULL || result->pcm_len == 0) {
        return ESP_OK;
    }

    fill_playback_config(&playback_config, &result->audio_config);

    ret = audio_service_start_output(&playback_config);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "start playback failed: %s", esp_err_to_name(ret));
        return ret;
    }

    written = audio_service_write_output(result->pcm,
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
    bool current;
    esp_err_t ret;

    if (applied != NULL) {
        *applied = false;
    }

    ai_lock();
    current = s_ai.snapshot.active &&
              s_ai.generation == generation &&
              (require_turn ? session_matches_required(result) : session_matches_optional(result)) &&
              (!require_turn || turn_matches_required(result));
    if (current) {
        s_ai.snapshot.state = AI_SERVICE_STATE_SPEAKING;
        s_ai.snapshot.last_error = ESP_OK;
        s_ai.snapshot.reply_pcm_len = result->pcm_len;
        s_ai.snapshot.updated_at_ms = ai_now_ms();
        copy_text(s_ai.snapshot.last_message,
                  sizeof(s_ai.snapshot.last_message),
                  result->text);
    }
    ai_unlock();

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
    notify_event(AI_SERVICE_EVENT_SPEAKING);
    notify_event(AI_SERVICE_EVENT_REPLY_TEXT);

    ret = play_audio_chunk(result);
    if (ret != ESP_OK) {
        set_error("AI Error", ret);
        return ret;
    }

    return ESP_OK;
}

static void map_cloud_error(const ws_client_result_t *result)
{
    if (strcmp(result->code, "voice_pipeline_busy") == 0) {
        set_error("AI Busy", ESP_FAIL);
        return;
    }
    set_error("AI Error", result->error == ESP_OK ? ESP_FAIL : result->error);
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
        return false;
    }

    if (cmd.type == AI_CMD_CANCEL) {
        (void)handle_cancel();
        free_command(&cmd);
        return AI_SERVICE_FLOW_DONE;
    }

    if (cmd.type == AI_CMD_END) {
        handle_end();
        free_command(&cmd);
        return AI_SERVICE_FLOW_DONE;
    }

    /* 正在处理 Cloud 等待时丢弃普通命令，避免并发 turn。 */
    free_command(&cmd);
    return ESP_OK;
}

static esp_err_t consume_pending_record_control(void)
{
    ai_command_t cmd = {0};

    if (s_ai.queue == NULL ||
        xQueueReceive(s_ai.queue, &cmd, 0) != pdTRUE) {
        return ESP_OK;
    }

    if (cmd.type == AI_CMD_CANCEL) {
        stop_audio_recording_best_effort();
        ai_lock();
        ++s_ai.generation;
        s_ai.snapshot.turn_id[0] = '\0';
        s_ai.snapshot.reply_pcm_len = 0;
        ai_unlock();
        set_listening_state();
        free_command(&cmd);
        return AI_SERVICE_FLOW_DONE;
    }

    if (cmd.type == AI_CMD_END) {
        stop_audio_recording_best_effort();
        handle_end();
        free_command(&cmd);
        return AI_SERVICE_FLOW_DONE;
    }

    /* 录音中丢弃普通 turn 命令，保持单 turn 线性流程。 */
    free_command(&cmd);
    return ESP_OK;
}

static esp_err_t consume_pending_hold_record_control(void)
{
    ai_command_t cmd = {0};

    if (s_ai.queue == NULL ||
        xQueueReceive(s_ai.queue, &cmd, 0) != pdTRUE) {
        return ESP_OK;
    }

    if (cmd.type == AI_CMD_RECORD_HOLD_STOP) {
        stop_audio_recording_best_effort();
        free_command(&cmd);
        return AI_SERVICE_RECORD_STOPPED;
    }

    if (cmd.type == AI_CMD_CANCEL) {
        stop_audio_recording_best_effort();
        ai_lock();
        ++s_ai.generation;
        s_ai.snapshot.turn_id[0] = '\0';
        s_ai.snapshot.reply_pcm_len = 0;
        ai_unlock();
        set_listening_state();
        free_command(&cmd);
        return AI_SERVICE_FLOW_DONE;
    }

    if (cmd.type == AI_CMD_END) {
        stop_audio_recording_best_effort();
        handle_end();
        free_command(&cmd);
        return AI_SERVICE_FLOW_DONE;
    }

    free_command(&cmd);
    return ESP_OK;
}

static esp_err_t wait_for_hello_ack(uint32_t generation)
{
    int64_t deadline = ai_now_ms() + AI_SERVICE_HELLO_TIMEOUT_MS;

    while (ai_now_ms() < deadline) {
        ws_client_result_t result;
        esp_err_t ret;

        ret = consume_pending_control();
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
    int64_t deadline = ai_now_ms() + (int64_t)s_ai.thinking_timeout_ms;
    bool hello_ack_seen = false;

    while (ai_now_ms() < deadline) {
        ws_client_result_t result;
        esp_err_t ret;

        ret = consume_pending_control();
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
    int64_t deadline = ai_now_ms() + s_ai.thinking_timeout_ms;

    while (ai_now_ms() < deadline) {
        ws_client_result_t result;
        esp_err_t ret;

        ret = consume_pending_control();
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
            /* 多段 TTS 需要继续消费后续 audio_chunk，直到 Cloud 明确发送 turn_done。 */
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
    esp_err_t ret;

    cleanup_runtime();

    ws_client_config_init_defaults(&ws_config);
    ws_config.uri = s_ai.cloud_uri;
    ws_config.device_id = s_ai.device_id;
    ws_config.output_audio_config.gain_db = AI_SERVICE_OUTPUT_GAIN_DB;

    ret = ws_client_create(&s_ai.client, &ws_config);
    if (ret != ESP_OK) {
        return ret;
    }

    ret = ws_client_connect(s_ai.client, &result);
    if (ret != ESP_OK) {
        cleanup_runtime();
        return is_reconnect_error(ret) ? AI_SERVICE_RECONNECT_REQUIRED : ret;
    }
    if (result.type != WS_CLIENT_RESULT_CONNECT_ACK || !result.accepted) {
        cleanup_runtime();
        return ESP_FAIL;
    }

    ret = ws_client_send_hello(s_ai.client, s_ai.snapshot.session_id, cold_start_warmup);
    if (ret != ESP_OK) {
        cleanup_runtime();
        return is_reconnect_error(ret) ? AI_SERVICE_RECONNECT_REQUIRED : ret;
    }

    ret = cold_start_warmup ? wait_for_hello_warmup(generation) :
        wait_for_hello_ack(generation);
    if (ret != ESP_OK && ret != AI_SERVICE_FLOW_DONE) {
        cleanup_runtime();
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
    esp_err_t ret;

    ai_lock();
    ++s_ai.generation;
    generation = s_ai.generation;
    s_ai.snapshot.turn_id[0] = '\0';
    s_ai.snapshot.reply_pcm_len = 0;
    ai_unlock();

    stop_audio_recording_best_effort();
    stop_audio_playback_best_effort();
    set_connecting_state();
    ret = connect_hello_with_retries(generation, false, false);
    if (ret == ESP_OK) {
        set_listening_state();
        return ESP_OK;
    }
    if (ret == AI_SERVICE_FLOW_DONE) {
        return ret;
    }

    set_error("Disconnected", ret == AI_SERVICE_RECONNECT_REQUIRED ? ESP_ERR_INVALID_STATE : ret);
    cleanup_runtime();
    return ret;
}

static void handle_activate(void)
{
    esp_err_t ret;
    uint32_t generation;

    if (s_ai.cloud_uri[0] == '\0') {
        set_error("AI Not Configured", ESP_ERR_INVALID_STATE);
        return;
    }

    if (!network_service_is_connected()) {
        set_error("Network Offline", ESP_ERR_INVALID_STATE);
        return;
    }

    if (s_ai.snapshot.active && s_ai.client != NULL) {
        ESP_LOGI(TAG, "AI activate ignored: already active state=%d", (int)s_ai.snapshot.state);
        return;
    }

    cleanup_runtime();

    ai_lock();
    ++s_ai.generation;
    generation = s_ai.generation;
    s_ai.snapshot.active = true;
    s_ai.snapshot.state = AI_SERVICE_STATE_IDLE;
    s_ai.snapshot.last_error = ESP_OK;
    s_ai.snapshot.reply_pcm_len = 0;
    s_ai.snapshot.turn_id[0] = '\0';
    make_session_id();
    copy_text(s_ai.snapshot.last_message,
              sizeof(s_ai.snapshot.last_message),
              "AI IDLE");
    s_ai.snapshot.updated_at_ms = ai_now_ms();
    ai_unlock();
    notify_event(AI_SERVICE_EVENT_IDLE);

    ret = connect_hello_with_retries(generation, true, true);
    if (ret != ESP_OK) {
        if (ret == AI_SERVICE_FLOW_DONE) {
            return;
        }
        if (s_ai.snapshot.state != AI_SERVICE_STATE_ERROR &&
            s_ai.snapshot.active) {
            set_error(ret == ESP_ERR_TIMEOUT ? "Timeout" :
                      ret == AI_SERVICE_RECONNECT_REQUIRED ? "Disconnected" : "AI Error",
                      ret == AI_SERVICE_RECONNECT_REQUIRED ? ESP_ERR_INVALID_STATE : ret);
        }
        cleanup_runtime();
        return;
    }

    vTaskDelay(pdMS_TO_TICKS(AI_SERVICE_WAKE_TAIL_GUARD_MS));

    ai_lock();
    bool current = s_ai.snapshot.active &&
                   s_ai.generation == generation &&
                   s_ai.client != NULL;
    ai_unlock();
    if (current) {
        set_listening_state();
    }
}

static esp_err_t send_current_audio_turn_and_wait(const void *pcm,
                                                  size_t pcm_len,
                                                  uint32_t duration_ms,
                                                  uint32_t generation)
{
    cloud_audio_stream_config_t audio_config;
    esp_err_t ret;

    cloud_protocol_default_audio_config(&audio_config);

    ret = ws_client_send_audio_turn(s_ai.client,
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
        set_listening_state();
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
        set_error(ret == ESP_ERR_TIMEOUT ? "Timeout" : "AI Error", ret);
    }
    cleanup_runtime();
}

static uint32_t audio_bytes_per_second(void)
{
    return AUDIO_SERVICE_DEFAULT_SAMPLE_RATE_HZ *
           AUDIO_SERVICE_DEFAULT_CHANNEL_COUNT *
           (AUDIO_SERVICE_DEFAULT_BITS_PER_SAMPLE / 8U);
}

static uint32_t clamp_record_duration_ms(uint32_t duration_ms, uint32_t max_duration_ms)
{
    if (max_duration_ms == 0) {
        max_duration_ms = AI_SERVICE_FIXED_RECORD_MAX_DURATION_MS;
    }
    if (duration_ms == 0 || duration_ms > max_duration_ms) {
        return max_duration_ms;
    }
    return duration_ms;
}

static void fill_record_config(audio_input_config_t *config)
{
    *config = (audio_input_config_t){
        .owner = AUDIO_INPUT_OWNER_RECORDING,
        .sample_rate_hz = AUDIO_SERVICE_DEFAULT_SAMPLE_RATE_HZ,
        .channel_count = AUDIO_SERVICE_DEFAULT_CHANNEL_COUNT,
        .bits_per_sample = AUDIO_SERVICE_DEFAULT_BITS_PER_SAMPLE,
        .frame_samples = AUDIO_SERVICE_DEFAULT_FRAME_SAMPLES,
        .mic_select = AUDIO_SERVICE_DEFAULT_MIC_SELECT,
        .mic_gain_db = AUDIO_SERVICE_DEFAULT_MIC_GAIN_DB,
    };
}

static esp_err_t start_recording_with_retry(const audio_input_config_t *config)
{
    esp_err_t ret = audio_service_start_input(config);
    if (ret == ESP_ERR_INVALID_STATE) {
        (void)audio_service_reset();
        ret = audio_service_start_input(config);
    }
    return ret;
}

static esp_err_t record_fixed_window(uint8_t *record_buffer,
                                     size_t record_buffer_size,
                                     uint32_t duration_ms,
                                     size_t *recorded_bytes)
{
    audio_input_config_t record_config;
    int64_t deadline;
    esp_err_t ret;
    size_t total_bytes = 0;

    if (recorded_bytes != NULL) {
        *recorded_bytes = 0;
    }

    fill_record_config(&record_config);
    ret = start_recording_with_retry(&record_config);
    if (ret != ESP_OK) {
        return ret;
    }

    deadline = ai_now_ms() + duration_ms;
    while (ai_now_ms() < deadline) {
        int read_ret;

        ret = consume_pending_record_control();
        if (ret != ESP_OK) {
            return ret;
        }

        size_t remaining = record_buffer_size - total_bytes;
        size_t read_size = remaining < AI_SERVICE_RECORD_CHUNK_BYTES ?
            remaining : AI_SERVICE_RECORD_CHUNK_BYTES;

        if (read_size == 0) {
            break;
        }

        /* 录音目标 buffer 由 AIService 持有，AudioService 只负责读取 input PCM。 */
        read_ret = audio_service_read_input(record_buffer + total_bytes,
                                            read_size,
                                            AI_SERVICE_RECORD_READ_TIMEOUT_MS);
        if (read_ret < 0) {
            (void)audio_service_stop_input(AUDIO_INPUT_OWNER_RECORDING);
            return ESP_FAIL;
        }
        if (read_ret == 0) {
            break;
        }
        total_bytes += (size_t)read_ret;
    }

    ret = consume_pending_record_control();
    if (ret != ESP_OK) {
        return ret;
    }

    ret = audio_service_stop_input(AUDIO_INPUT_OWNER_RECORDING);
    if (ret != ESP_OK) {
        return ret;
    }

    if (recorded_bytes != NULL) {
        *recorded_bytes = total_bytes;
    }

    return total_bytes > 0 ? ESP_OK : ESP_ERR_INVALID_SIZE;
}

static esp_err_t record_hold_window(uint8_t *record_buffer,
                                    size_t record_buffer_size,
                                    uint32_t max_duration_ms,
                                    size_t *recorded_bytes)
{
    audio_input_config_t record_config;
    int64_t deadline;
    bool input_stopped = false;
    bool has_read_once = false;
    esp_err_t ret;
    size_t total_bytes = 0;

    if (recorded_bytes != NULL) {
        *recorded_bytes = 0;
    }

    fill_record_config(&record_config);
    ret = start_recording_with_retry(&record_config);
    if (ret != ESP_OK) {
        return ret;
    }

    deadline = ai_now_ms() + max_duration_ms;
    while (ai_now_ms() < deadline) {
        int read_ret;

        if (has_read_once) {
            ret = consume_pending_hold_record_control();
            if (ret == AI_SERVICE_RECORD_STOPPED) {
                input_stopped = true;
                break;
            }
            if (ret != ESP_OK) {
                return ret;
            }
        }

        size_t remaining = record_buffer_size - total_bytes;
        size_t read_size = remaining < AI_SERVICE_RECORD_CHUNK_BYTES ?
            remaining : AI_SERVICE_RECORD_CHUNK_BYTES;

        if (read_size == 0) {
            break;
        }

        read_ret = audio_service_read_input(record_buffer + total_bytes,
                                            read_size,
                                            AI_SERVICE_RECORD_READ_TIMEOUT_MS);
        if (read_ret < 0) {
            (void)audio_service_stop_input(AUDIO_INPUT_OWNER_RECORDING);
            return ESP_FAIL;
        }
        if (read_ret == 0) {
            continue;
        }
        total_bytes += (size_t)read_ret;
        has_read_once = true;
    }

    if (!input_stopped) {
        ret = audio_service_stop_input(AUDIO_INPUT_OWNER_RECORDING);
        if (ret != ESP_OK) {
            return ret;
        }
    }

    if (recorded_bytes != NULL) {
        *recorded_bytes = total_bytes;
    }

    return total_bytes > 0 ? ESP_OK : ESP_ERR_INVALID_SIZE;
}

static uint32_t duration_from_recorded_bytes(size_t recorded_bytes)
{
    uint32_t bytes_per_second = audio_bytes_per_second();

    if (bytes_per_second == 0) {
        return 0;
    }
    return (uint32_t)(((uint64_t)recorded_bytes * 1000U) / bytes_per_second);
}

static void handle_submit_pcm_turn(ai_command_t *cmd)
{
    esp_err_t ret;
    uint32_t generation;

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

    begin_audio_turn("Thinking...", &generation);
    ret = send_current_audio_turn_and_wait(cmd->pcm,
                                           cmd->pcm_len,
                                           cmd->duration_ms,
                                           generation);
    finish_audio_turn_result(ret);
}

static void handle_record_and_submit_turn(ai_command_t *cmd)
{
    uint8_t *record_buffer;
    size_t recorded_bytes = 0;
    uint32_t duration_ms = clamp_record_duration_ms(cmd->duration_ms,
                                                    AI_SERVICE_FIXED_RECORD_MAX_DURATION_MS);
    uint32_t actual_duration_ms;
    uint32_t generation;
    bool ready;
    esp_err_t ret;

    ai_lock();
    ready = s_ai.snapshot.active &&
            s_ai.client != NULL &&
            s_ai.snapshot.state == AI_SERVICE_STATE_LISTENING;
    ai_unlock();

    if (!ready) {
        set_error("AI Not Ready", ESP_ERR_INVALID_STATE);
        return;
    }

    record_buffer = malloc(AI_SERVICE_RECORD_BUFFER_BYTES);
    if (record_buffer == NULL) {
        set_error("Audio Error", ESP_ERR_NO_MEM);
        cleanup_runtime();
        return;
    }

    begin_record_turn(&generation);
    ret = record_fixed_window(record_buffer,
                              AI_SERVICE_RECORD_BUFFER_BYTES,
                              duration_ms,
                              &recorded_bytes);
    if (ret != ESP_OK) {
        free(record_buffer);
        if (ret == AI_SERVICE_FLOW_DONE) {
            return;
        }
        set_error("Audio Error", ret);
        cleanup_runtime();
        return;
    }

    actual_duration_ms = duration_from_recorded_bytes(recorded_bytes);
    ESP_LOGI(TAG,
             "record turn bytes=%u duration_ms=%u",
             (unsigned)recorded_bytes,
             (unsigned)actual_duration_ms);

    set_thinking_message("Thinking...");
    ret = send_current_audio_turn_and_wait(record_buffer,
                                           recorded_bytes,
                                           actual_duration_ms,
                                           generation);
    free(record_buffer);
    finish_audio_turn_result(ret);
}

static void handle_record_hold_start(ai_command_t *cmd)
{
    uint8_t *record_buffer;
    size_t recorded_bytes = 0;
    uint32_t max_duration_ms = clamp_record_duration_ms(cmd->duration_ms,
                                                       AI_SERVICE_HOLD_RECORD_MAX_DURATION_MS);
    uint32_t actual_duration_ms;
    uint32_t generation;
    bool ready;
    esp_err_t ret;

    ai_lock();
    ready = s_ai.snapshot.active &&
            s_ai.client != NULL &&
            s_ai.snapshot.state == AI_SERVICE_STATE_LISTENING;
    ai_unlock();

    if (!ready) {
        set_error("AI Not Ready", ESP_ERR_INVALID_STATE);
        return;
    }

    record_buffer = malloc(AI_SERVICE_RECORD_BUFFER_BYTES);
    if (record_buffer == NULL) {
        set_error("Audio Error", ESP_ERR_NO_MEM);
        cleanup_runtime();
        return;
    }

    begin_record_turn(&generation);
    ret = record_hold_window(record_buffer,
                             AI_SERVICE_RECORD_BUFFER_BYTES,
                             max_duration_ms,
                             &recorded_bytes);
    if (ret != ESP_OK) {
        free(record_buffer);
        if (ret == AI_SERVICE_FLOW_DONE) {
            return;
        }
        set_error("Audio Error", ret);
        cleanup_runtime();
        return;
    }

    actual_duration_ms = duration_from_recorded_bytes(recorded_bytes);
    ESP_LOGI(TAG,
             "record hold turn bytes=%u duration_ms=%u",
             (unsigned)recorded_bytes,
             (unsigned)actual_duration_ms);

    set_thinking_message("Thinking...");
    ret = send_current_audio_turn_and_wait(record_buffer,
                                           recorded_bytes,
                                           actual_duration_ms,
                                           generation);
    free(record_buffer);
    finish_audio_turn_result(ret);
}

static esp_err_t handle_cancel(void)
{
    esp_err_t ret = ESP_OK;

    if (!s_ai.snapshot.active) {
        set_state(AI_SERVICE_STATE_IDLE, false, ESP_OK, "", AI_SERVICE_EVENT_DONE);
        return ESP_OK;
    }

    ++s_ai.generation;
    stop_audio_recording_best_effort();
    stop_audio_playback_best_effort();
    if (s_ai.client != NULL && s_ai.snapshot.turn_id[0] != '\0') {
        ret = ws_client_cancel_turn(s_ai.client,
                                    s_ai.snapshot.session_id,
                                    s_ai.snapshot.turn_id,
                                    "user_cancel");
    }

    ai_lock();
    s_ai.snapshot.turn_id[0] = '\0';
    s_ai.snapshot.reply_pcm_len = 0;
    ai_unlock();

    if (ret != ESP_OK && is_reconnect_error(ret)) {
        return reconnect_to_listening();
    }

    set_listening_state();
    return ESP_OK;
}

static void handle_end(void)
{
    ++s_ai.generation;
    stop_audio_recording_best_effort();
    stop_audio_playback_best_effort();
    if (s_ai.client != NULL && s_ai.snapshot.session_id[0] != '\0') {
        (void)ws_client_end_session(s_ai.client, s_ai.snapshot.session_id);
    }
    cleanup_runtime();
    set_state(AI_SERVICE_STATE_IDLE, false, ESP_OK, "", AI_SERVICE_EVENT_DONE);
}

static void handle_command(ai_command_t *cmd)
{
    switch (cmd->type) {
    case AI_CMD_ACTIVATE:
        handle_activate();
        break;
    case AI_CMD_SUBMIT_PCM_TURN:
        handle_submit_pcm_turn(cmd);
        break;
    case AI_CMD_RECORD_AND_SUBMIT_TURN:
        handle_record_and_submit_turn(cmd);
        break;
    case AI_CMD_RECORD_HOLD_START:
        handle_record_hold_start(cmd);
        break;
    case AI_CMD_RECORD_HOLD_STOP:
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

    free_command(cmd);
}

static void ai_worker_task(void *arg)
{
    (void)arg;

    while (true) {
        ai_command_t cmd = {0};

        if (xQueueReceive(s_ai.queue, &cmd, pdMS_TO_TICKS(AI_SERVICE_QUEUE_WAIT_MS)) != pdTRUE) {
            continue;
        }

        handle_command(&cmd);
    }
}

static esp_err_t post_command(ai_command_t *cmd)
{
    if (!s_ai.initialized || s_ai.queue == NULL) {
        free_command(cmd);
        return ESP_ERR_INVALID_STATE;
    }

    if (xQueueSend(s_ai.queue, cmd, pdMS_TO_TICKS(50)) != pdTRUE) {
        free_command(cmd);
        return ESP_ERR_TIMEOUT;
    }

    return ESP_OK;
}

void ai_service_config_init_defaults(ai_service_config_t *config)
{
    if (config == NULL) {
        return;
    }

    *config = (ai_service_config_t){
        .cloud_uri = AI_SERVICE_CLOUD_URI,
        .device_id = AI_SERVICE_DEVICE_ID,
        .thinking_timeout_ms = AI_SERVICE_DEFAULT_THINKING_TIMEOUT_MS,
    };
}

esp_err_t ai_service_init(const ai_service_config_t *config)
{
    ai_service_config_t defaults;

    if (s_ai.initialized) {
        return ESP_OK;
    }

    if (config == NULL) {
        ai_service_config_init_defaults(&defaults);
        config = &defaults;
    }

    memset(&s_ai, 0, sizeof(s_ai));
    copy_text(s_ai.cloud_uri, sizeof(s_ai.cloud_uri), config->cloud_uri);
    make_device_id(s_ai.device_id, sizeof(s_ai.device_id), config->device_id);
    s_ai.thinking_timeout_ms = config->thinking_timeout_ms == 0 ?
        AI_SERVICE_DEFAULT_THINKING_TIMEOUT_MS : config->thinking_timeout_ms;
    s_ai.event_cb = config->event_cb;
    s_ai.event_ctx = config->event_ctx;

    s_ai.lock = xSemaphoreCreateMutex();
    if (s_ai.lock == NULL) {
        return ESP_ERR_NO_MEM;
    }

    s_ai.queue = xQueueCreate(AI_SERVICE_COMMAND_QUEUE_LEN, sizeof(ai_command_t));
    if (s_ai.queue == NULL) {
        return ESP_ERR_NO_MEM;
    }

    s_ai.snapshot.state = AI_SERVICE_STATE_IDLE;
    s_ai.snapshot.last_error = ESP_OK;
    s_ai.snapshot.updated_at_ms = ai_now_ms();
    s_ai.initialized = true;

    ESP_LOGI(TAG, "AIService init uri=%s device_id=%s",
             s_ai.cloud_uri[0] != '\0' ? s_ai.cloud_uri : "(not configured)",
             s_ai.device_id);
    return ESP_OK;
}

esp_err_t ai_service_start(void)
{
    if (!s_ai.initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    if (s_ai.started) {
        return ESP_OK;
    }

    if (xTaskCreate(ai_worker_task,
                    "ai_service",
                    AI_SERVICE_WORKER_STACK_SIZE,
                    NULL,
                    (UBaseType_t)AI_SERVICE_WORKER_PRIORITY,
                    &s_ai.worker) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }

    s_ai.started = true;
    return ESP_OK;
}

esp_err_t ai_service_activate(void)
{
    ai_command_t cmd = {
        .type = AI_CMD_ACTIVATE,
    };

    return post_command(&cmd);
}

esp_err_t ai_service_deactivate(void)
{
    return ai_service_end();
}

esp_err_t ai_service_cancel(void)
{
    ai_command_t cmd = {
        .type = AI_CMD_CANCEL,
    };

    return post_command(&cmd);
}

esp_err_t ai_service_end(void)
{
    ai_command_t cmd = {
        .type = AI_CMD_END,
    };

    return post_command(&cmd);
}

esp_err_t ai_service_submit_pcm_turn(const void *pcm, size_t pcm_len, uint32_t duration_ms)
{
    ai_command_t cmd = {
        .type = AI_CMD_SUBMIT_PCM_TURN,
        .pcm_len = pcm_len,
        .duration_ms = duration_ms,
    };

    if (pcm == NULL || pcm_len == 0) {
        return ESP_ERR_INVALID_ARG;
    }

    cmd.pcm = malloc(pcm_len);
    if (cmd.pcm == NULL) {
        return ESP_ERR_NO_MEM;
    }
    memcpy(cmd.pcm, pcm, pcm_len);

    return post_command(&cmd);
}

esp_err_t ai_service_record_and_submit_turn(uint32_t duration_ms)
{
    ai_command_t cmd = {
        .type = AI_CMD_RECORD_AND_SUBMIT_TURN,
        .duration_ms = duration_ms,
    };

    if (duration_ms == 0) {
        return ESP_ERR_INVALID_ARG;
    }

    return post_command(&cmd);
}

esp_err_t ai_service_record_hold_start(uint32_t max_duration_ms)
{
    ai_command_t cmd = {
        .type = AI_CMD_RECORD_HOLD_START,
        .duration_ms = max_duration_ms,
    };

    if (max_duration_ms == 0) {
        return ESP_ERR_INVALID_ARG;
    }

    return post_command(&cmd);
}

esp_err_t ai_service_record_hold_stop(void)
{
    ai_command_t cmd = {
        .type = AI_CMD_RECORD_HOLD_STOP,
    };

    return post_command(&cmd);
}

bool ai_service_is_active(void)
{
    bool active;

    ai_lock();
    active = s_ai.snapshot.active;
    ai_unlock();
    return active;
}

void ai_service_get_snapshot(ai_service_snapshot_t *out)
{
    if (out == NULL) {
        return;
    }

    ai_lock();
    *out = s_ai.snapshot;
    ai_unlock();
}

#ifdef AI_SERVICE_HOST_TEST
void ai_service_test_reset(void)
{
    cleanup_runtime();
    memset(&s_ai, 0, sizeof(s_ai));
}

bool ai_service_test_step(uint32_t timeout_ms)
{
    ai_command_t cmd = {0};

    if (s_ai.queue == NULL ||
        xQueueReceive(s_ai.queue, &cmd, pdMS_TO_TICKS(timeout_ms)) != pdTRUE) {
        return false;
    }

    handle_command(&cmd);
    return true;
}
#endif
