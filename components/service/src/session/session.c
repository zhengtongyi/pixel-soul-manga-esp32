#include "session_internal.h"

#ifndef SESSION_HOST_TEST
#ifdef ESP_PLATFORM
#define SESSION_ENABLE_WORKER 1
#endif
#endif

#ifdef SESSION_ENABLE_WORKER
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#endif

#include <stdio.h>
#include <string.h>

#ifdef ESP_PLATFORM
#include "esp_log.h"
#endif

#define SESSION_TRACE_ID_START "session_start"
#define SESSION_TRACE_ID_WAKE  "wake_start"
#ifdef ESP_PLATFORM
#define TAG "session"
#endif
#ifdef SESSION_ENABLE_WORKER
#define SESSION_WORKER_STACK_SIZE 8192U
#define SESSION_WORKER_PRIORITY   5U
#define SESSION_WORKER_POLL_MS    50U
#define SESSION_WORKER_STOP_WAIT_MS 500U
#endif

static session_snapshot_t s_session = {
    .state = SESSION_STATE_IDLE,
    .last_error = ESP_OK,
};
static session_update_cb_t s_session_update_cb;
static void *s_session_update_ctx;
#ifdef SESSION_ENABLE_WORKER
static TaskHandle_t s_session_worker_task;
static volatile bool s_session_worker_running;
#endif

static esp_err_t session_start_transport(const session_config_t *config);
static esp_err_t session_send_json(const char *json, size_t len);
static esp_err_t session_set_downlink_enabled(bool enabled);
static void session_set_voice_input(bool open);
static esp_err_t session_set_audio_publish(bool enabled);
static esp_err_t session_publish_voice_prefix(void);
static esp_err_t session_apply_publish(bool enabled);
static esp_err_t session_apply_prefix(void);
static esp_err_t session_interrupt_output_local(const char *reason);
static esp_err_t session_clear_uplink(void);
static void session_clear_downlink(void);
static esp_err_t session_interrupt_downlink(void);
static esp_err_t session_stop_reason(const char *reason);
static esp_err_t session_close_timeout(void);
static esp_err_t session_close_local(esp_err_t reason);
static esp_err_t session_send_mismatch(const char *session_id);
static esp_err_t session_parse_json(const char *json, protocol_message_t *msg);
static esp_err_t session_handle_json(const char *json);
static esp_err_t session_handle_start_ack(const protocol_message_t *msg);
static esp_err_t session_handle_turn_new(const protocol_message_t *msg);
static esp_err_t session_handle_output_text(const protocol_message_t *msg);
static esp_err_t session_handle_turn_done(const protocol_message_t *msg);
static esp_err_t session_handle_turn_terminate_ack(const protocol_message_t *msg);
static esp_err_t session_handle_close(const protocol_message_t *msg);
static esp_err_t session_handle_error(const protocol_message_t *msg);
static esp_err_t session_enter_error(esp_err_t error);
static bool session_match_session(const protocol_message_t *msg);
static bool session_match_turn(const protocol_message_t *msg);
static esp_err_t session_read_output(session_output_snapshot_t *out);
static esp_err_t session_sync_output(bool notify_if_changed);
static void session_notify_update(void);
static void session_reset_snapshot(void);
#ifdef SESSION_ENABLE_WORKER
static esp_err_t session_start_worker(void);
static void session_stop_worker(void);
static void session_worker_task(void *arg);
#endif

esp_err_t session_start(const session_config_t *config)
{
    if (config == NULL || config->client_id == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    session_reset_snapshot();
    s_session_update_cb = config->update_cb;
    s_session_update_ctx = config->update_ctx;

    esp_err_t ret = session_start_transport(config);
    if (ret != ESP_OK) {
        s_session.last_error = ret;
        s_session.state = SESSION_STATE_ERROR;
        session_notify_update();
        return ret;
    }

    char json[PROTOCOL_JSON_MAX_LEN];
    size_t json_len = 0;
    ret = protocol_build_session_start(config->client_id,
                                                 SESSION_TRACE_ID_START,
                                                 json,
                                                 sizeof(json),
                                                 &json_len);
    if (ret != ESP_OK) {
        (void)session_close_local(ret);
        s_session.last_error = ret;
        s_session.state = SESSION_STATE_ERROR;
        session_notify_update();
        return ret;
    }

    ret = session_send_json(json, json_len);
    if (ret != ESP_OK) {
        (void)session_close_local(ret);
        s_session.last_error = ret;
        s_session.state = SESSION_STATE_ERROR;
        session_notify_update();
        return ret;
    }
#ifdef SESSION_ENABLE_WORKER
    ret = session_start_worker();
    if (ret != ESP_OK) {
        (void)session_close_local(ret);
        s_session.last_error = ret;
        s_session.state = SESSION_STATE_ERROR;
        session_notify_update();
        return ret;
    }
#endif
    return ESP_OK;
}

esp_err_t session_stop(void)
{
    return session_stop_reason("client_request");
}

esp_err_t session_stop_with_reason(const char *reason)
{
    return session_stop_reason(reason);
}

esp_err_t session_set_output_ducking(bool enabled)
{
#ifdef SESSION_HOST_TEST
    extern esp_err_t session_test_on_output_ducking(bool enabled) __attribute__((weak));
    esp_err_t ret = session_test_on_output_ducking != NULL ?
        session_test_on_output_ducking(enabled) : ESP_OK;
#else
#ifdef ESP_PLATFORM
    esp_err_t ret = session_adapter_set_output_ducking(enabled);
#else
    esp_err_t ret = session_adapter_set_output_ducking != NULL ?
        session_adapter_set_output_ducking(enabled) : ESP_OK;
#endif
#endif
#ifdef ESP_PLATFORM
    if (ret == ESP_OK) {
        ESP_LOGI(TAG,
                 "SESSION_DUCK enabled=%d state=%d output_active=%d ret=%s",
                 enabled ? 1 : 0,
                 s_session.state,
                 s_session.output_context_active ? 1 : 0,
                 esp_err_to_name(ret));
    } else {
        ESP_LOGW(TAG,
                 "SESSION_DUCK enabled=%d state=%d output_active=%d ret=%s",
                 enabled ? 1 : 0,
                 s_session.state,
                 s_session.output_context_active ? 1 : 0,
                 esp_err_to_name(ret));
    }
#endif
    return ret;
}

static esp_err_t session_set_audio_publish(bool enabled)
{
    esp_err_t ret = session_clear_uplink();
    if (ret != ESP_OK && enabled) {
        return ret;
    }

    esp_err_t apply_ret = session_apply_publish(enabled);
    if (apply_ret != ESP_OK) {
        ret = apply_ret;
    }
    if (ret == ESP_OK || !enabled) {
        s_session.audio_publish_enabled = enabled;
        s_session.streaming_enabled = enabled;
    }
    return ret;
}

static esp_err_t session_publish_voice_prefix(void)
{
    return session_apply_prefix();
}

esp_err_t session_handle_voice_activity_start(void)
{
    if (!s_session.voice_input_open || s_session.audio_publish_enabled) {
        return ESP_OK;
    }

    esp_err_t ret = session_set_audio_publish(true);
    if (ret != ESP_OK) {
        return ret;
    }
    ret = session_publish_voice_prefix();
    if (ret != ESP_OK) {
        (void)session_set_audio_publish(false);
    }
    return ret;
}

esp_err_t session_handle_voice_activity_end(void)
{
    if (!s_session.audio_publish_enabled && !s_session.streaming_enabled) {
        return ESP_OK;
    }
    return session_set_audio_publish(false);
}

esp_err_t session_terminate_turn(const char *reason)
{
    if (!s_session.session_active ||
        s_session.state != SESSION_STATE_SPEAKING ||
        !s_session.output_context_active ||
        s_session.session_id[0] == '\0' ||
        s_session.active_turn_id[0] == '\0') {
        return ESP_ERR_INVALID_STATE;
    }

    const char *terminate_reason = (reason != NULL && reason[0] != '\0') ? reason : "client_request";
    char session_id[PROTOCOL_ID_MAX_LEN];
    char turn_id[PROTOCOL_ID_MAX_LEN];
    snprintf(session_id, sizeof(session_id), "%s", s_session.session_id);
    snprintf(turn_id, sizeof(turn_id), "%s", s_session.active_turn_id);

    esp_err_t local_ret = session_interrupt_output_local(terminate_reason);

    extern esp_err_t protocol_build_turn_terminate(const char *session_id,
                                                   const char *turn_id,
                                                   const char *trace_id,
                                                   const char *reason,
                                                   char *out,
                                                   size_t out_size,
                                                   size_t *out_len) __attribute__((weak));
    if (protocol_build_turn_terminate == NULL) {
        return local_ret == ESP_OK ? ESP_ERR_NOT_SUPPORTED : local_ret;
    }

    char json[PROTOCOL_JSON_MAX_LEN];
    size_t json_len = 0;
    esp_err_t ret = protocol_build_turn_terminate(session_id,
                                                  turn_id,
                                                  terminate_reason,
                                                  terminate_reason,
                                                  json,
                                                  sizeof(json),
                                                  &json_len);
    if (ret == ESP_OK) {
        ret = session_send_json(json, json_len);
    }
    return ret == ESP_OK ? local_ret : ret;
}

static esp_err_t session_interrupt_output_local(const char *reason)
{
    (void)reason;

    if (!s_session.session_active ||
        s_session.state != SESSION_STATE_SPEAKING ||
        !s_session.output_context_active) {
        return ESP_ERR_INVALID_STATE;
    }

    esp_err_t ret = session_set_audio_publish(false);

    esp_err_t duck_ret = session_set_output_ducking(false);
    if (ret == ESP_OK && duck_ret != ESP_OK) {
        ret = duck_ret;
    }
    esp_err_t downlink_ret = session_set_downlink_enabled(false);
    if (ret == ESP_OK && downlink_ret != ESP_OK) {
        ret = downlink_ret;
    }

    esp_err_t interrupt_ret = session_interrupt_downlink();
    if (ret == ESP_OK && interrupt_ret != ESP_OK) {
        ret = interrupt_ret;
    }
    snprintf(s_session.active_turn_id, sizeof(s_session.active_turn_id), "-1");
    s_session.input_text[0] = '\0';
    s_session.output_text[0] = '\0';
    s_session.output_context_active = false;
    s_session.output_playback_active = false;
    s_session.output_pending_done = false;
    s_session.output_backlog_ms = 0;
    s_session.audio_publish_enabled = false;
    s_session.streaming_enabled = false;
    s_session.state = SESSION_STATE_LISTENING;
    s_session.last_error = ESP_OK;
    session_set_voice_input(true);
    session_notify_update();
    return ret;
}

esp_err_t session_poll_output_state(void)
{
    return session_sync_output(true);
}

static esp_err_t session_stop_reason(const char *reason)
{
    esp_err_t ret = ESP_OK;
    const char *close_reason = (reason != NULL && reason[0] != '\0') ? reason : "client_request";
    if (s_session.session_active) {
        extern esp_err_t protocol_build_session_close(const char *session_id,
                                                      const char *trace_id,
                                                      const char *reason,
                                                      char *out,
                                                      size_t out_size,
                                                      size_t *out_len) __attribute__((weak));
        if (protocol_build_session_close != NULL) {
            char close_json[PROTOCOL_JSON_MAX_LEN];
            size_t close_len = 0;
            ret = protocol_build_session_close(s_session.session_id,
                                               close_reason,
                                               close_reason,
                                               close_json,
                                               sizeof(close_json),
                                               &close_len);
            if (ret == ESP_OK) {
                ret = session_send_json(close_json, close_len);
            }
        }
    }
    esp_err_t close_ret = session_close_local(ESP_OK);
    if (ret == ESP_OK) {
        ret = close_ret;
    }
    return ret;
}

esp_err_t session_handle_websocket_rx(const session_ws_rx_item_t *item)
{
    if (item == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (item->type == SESSION_WS_RX_IDLE_TIMEOUT) {
#ifdef ESP_PLATFORM
        ESP_LOGW(TAG, "SESSION_RX: idle_timeout");
#endif
        return session_close_timeout();
    }
    if (item->type == SESSION_WS_RX_CLOSED) {
#ifdef ESP_PLATFORM
        ESP_LOGW(TAG, "SESSION_RX: closed");
#endif
        return session_close_local(ESP_OK);
    }
    if (item->type == SESSION_WS_RX_ERROR) {
#ifdef ESP_PLATFORM
        ESP_LOGW(TAG, "SESSION_RX: error err=%s", esp_err_to_name(item->error));
#endif
        return session_close_local(item->error == ESP_OK ? ESP_FAIL : item->error);
    }
    if (item->type == SESSION_WS_RX_JSON) {
#ifdef ESP_PLATFORM
        ESP_LOGI(TAG, "SESSION_RX: json len=%u data=%.*s", (unsigned)item->len, item->len > 160 ? 160 : (int)item->len, item->data);
#endif
        return session_handle_json(item->data);
    }
    return ESP_ERR_NOT_SUPPORTED;
}

session_snapshot_t session_get_snapshot(void)
{
    return s_session;
}

#ifdef SESSION_HOST_TEST
void session_test_reset(void)
{
    session_reset_snapshot();
}

esp_err_t session_test_set_audio_publish(bool enabled)
{
    return session_set_audio_publish(enabled);
}

esp_err_t session_test_feed_idle_timeout(void)
{
    return session_close_timeout();
}

esp_err_t session_test_feed_websocket_rx(const session_ws_rx_item_t *item)
{
    return session_handle_websocket_rx(item);
}

esp_err_t session_test_feed_json(const char *json)
{
    return session_handle_json(json);
}
#endif

static esp_err_t session_handle_json(const char *json)
{
    protocol_message_t msg;
    esp_err_t ret = session_parse_json(json, &msg);
    if (ret != ESP_OK) {
        return ret;
    }

    switch (msg.type) {
    case PROTOCOL_MSG_SESSION_START_ACK:
        return session_handle_start_ack(&msg);
    case PROTOCOL_MSG_TURN_NEW:
        return session_handle_turn_new(&msg);
    case PROTOCOL_MSG_OUTPUT_TEXT:
        return session_handle_output_text(&msg);
    case PROTOCOL_MSG_TURN_DONE:
        return session_handle_turn_done(&msg);
    case PROTOCOL_MSG_TURN_TERMINATE_ACK:
        return session_handle_turn_terminate_ack(&msg);
    case PROTOCOL_MSG_SESSION_CLOSE:
        return session_handle_close(&msg);
    case PROTOCOL_MSG_ERROR:
        return session_handle_error(&msg);
    default:
        return ESP_ERR_INVALID_STATE;
    }
}

static esp_err_t session_parse_json(const char *json, protocol_message_t *msg)
{
    extern esp_err_t protocol_parse_text(const char *json,
                                         size_t len,
                                         protocol_message_t *out,
                                         protocol_error_t *error) __attribute__((weak));
    if (protocol_parse_text == NULL) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    if (json == NULL || msg == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    protocol_error_t error;
    esp_err_t ret = protocol_parse_text(json, strlen(json), msg, &error);
    if (ret != ESP_OK) {
#ifdef ESP_PLATFORM
        ESP_LOGW(TAG,
                 "SESSION_PARSE: fail ret=%s code=%s message=%s",
                 esp_err_to_name(ret),
                 error.code,
                 error.message);
#endif
        return session_enter_error(ret);
    }

#ifdef ESP_PLATFORM
    ESP_LOGI(TAG,
             "SESSION_PARSE: type=%d session=%s turn=%s",
             msg->type,
             msg->session_id,
             msg->turn_id);
#endif
    return ESP_OK;
}

static esp_err_t session_handle_start_ack(const protocol_message_t *msg)
{
    extern esp_err_t protocol_build_wake_start(const char *session_id,
                                               const char *trace_id,
                                               const char *reason,
                                               bool cold_start_warmup,
                                               char *out,
                                               size_t out_size,
                                               size_t *out_len) __attribute__((weak));
    if (protocol_build_wake_start == NULL) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    if (msg == NULL || !msg->accepted || msg->session_id[0] == '\0') {
        return session_enter_error(ESP_ERR_INVALID_STATE);
    }

    char wake_json[PROTOCOL_JSON_MAX_LEN];
    size_t wake_len = 0;
    esp_err_t ret = protocol_build_wake_start(msg->session_id,
                                              SESSION_TRACE_ID_WAKE,
                                              "wake_word",
                                              true,
                                              wake_json,
                                              sizeof(wake_json),
                                              &wake_len);
    if (ret != ESP_OK) {
        return session_enter_error(ret);
    }

    ret = session_send_json(wake_json, wake_len);
    if (ret != ESP_OK) {
        return session_enter_error(ret);
    }

    s_session.state = SESSION_STATE_LISTENING;
    s_session.session_active = true;
    s_session.wake_sent = true;
    session_set_voice_input(false);
    s_session.audio_publish_enabled = false;
    s_session.streaming_enabled = false;
    snprintf(s_session.session_id, sizeof(s_session.session_id), "%s", msg->session_id);
    s_session.last_error = ESP_OK;
    session_notify_update();
    return ESP_OK;
}

static esp_err_t session_handle_turn_new(const protocol_message_t *msg)
{
    if (!session_match_session(msg) || msg->turn_id[0] == '\0') {
        return ESP_ERR_INVALID_STATE;
    }

    (void)session_set_downlink_enabled(true);
    if (s_session.output_context_active) {
        session_clear_downlink();
    }
    snprintf(s_session.active_turn_id, sizeof(s_session.active_turn_id), "%s", msg->turn_id);
    snprintf(s_session.input_text, sizeof(s_session.input_text), "%s", msg->text);
    s_session.output_text[0] = '\0';
    s_session.output_context_active = true;
    s_session.output_playback_active = false;
    s_session.output_pending_done = false;
    s_session.output_backlog_ms = 0;
    s_session.state = msg->text[0] != '\0' ? SESSION_STATE_THINKING : SESSION_STATE_LISTENING;
    s_session.last_error = ESP_OK;
    session_set_voice_input(false);
    session_notify_update();
    return ESP_OK;
}

static esp_err_t session_handle_output_text(const protocol_message_t *msg)
{
    if (!session_match_session(msg)) {
        return session_send_mismatch(msg != NULL ? msg->session_id : "");
    }
    if (!session_match_turn(msg)) {
        return ESP_OK;
    }

    if (s_session.audio_publish_enabled) {
        esp_err_t ret = session_set_audio_publish(false);
        if (ret != ESP_OK) {
            return session_enter_error(ret);
        }
    }
    s_session.output_context_active = true;
    s_session.state = SESSION_STATE_SPEAKING;
    snprintf(s_session.output_text, sizeof(s_session.output_text), "%s", msg->text);
    s_session.last_error = ESP_OK;
    session_set_voice_input(false);
    session_notify_update();
    return ESP_OK;
}

static esp_err_t session_handle_turn_done(const protocol_message_t *msg)
{
    if (!session_match_session(msg)) {
        return session_send_mismatch(msg != NULL ? msg->session_id : "");
    }
    if (!session_match_turn(msg)) {
        return ESP_OK;
    }

    s_session.output_pending_done = true;
    esp_err_t ret = session_sync_output(false);
    if (ret != ESP_OK) {
        return ret;
    }
    s_session.last_error = ESP_OK;
    session_notify_update();
    return ESP_OK;
}

static esp_err_t session_handle_turn_terminate_ack(const protocol_message_t *msg)
{
    if (!session_match_session(msg)) {
        return session_send_mismatch(msg != NULL ? msg->session_id : "");
    }

    if (session_match_turn(msg)) {
        s_session.last_error = ESP_OK;
    }
    return ESP_OK;
}

static esp_err_t session_handle_close(const protocol_message_t *msg)
{
    if (!session_match_session(msg)) {
        return session_send_mismatch(msg != NULL ? msg->session_id : "");
    }
    return session_close_local(ESP_OK);
}

static esp_err_t session_handle_error(const protocol_message_t *msg)
{
    if (msg != NULL && strcmp(msg->error.code, "server_busy") == 0 && msg->error.retryable) {
        s_session.last_error = ESP_OK;
        return ESP_OK;
    }

    s_session.last_error = ESP_FAIL;
    s_session.state = SESSION_STATE_ERROR;
    s_session.output_context_active = false;
    s_session.output_playback_active = false;
    s_session.output_pending_done = false;
    s_session.output_backlog_ms = 0;
    session_set_voice_input(false);
    session_clear_downlink();
    session_notify_update();
    return ESP_FAIL;
}

static esp_err_t session_enter_error(esp_err_t error)
{
    s_session.last_error = error == ESP_OK ? ESP_FAIL : error;
    s_session.state = SESSION_STATE_ERROR;
    session_set_voice_input(false);
    session_notify_update();
    return s_session.last_error;
}

static bool session_match_session(const protocol_message_t *msg)
{
    return msg != NULL &&
           s_session.session_active &&
           strcmp(msg->session_id, s_session.session_id) == 0;
}

static bool session_match_turn(const protocol_message_t *msg)
{
    return session_match_session(msg) &&
           strcmp(msg->turn_id, s_session.active_turn_id) == 0;
}

static esp_err_t session_start_transport(const session_config_t *config)
{
#ifdef SESSION_HOST_TEST
    (void)config;
    return ESP_OK;
#else
    return session_adapter_start_transport(config);
#endif
}

static esp_err_t session_send_json(const char *json, size_t len)
{
#ifdef SESSION_HOST_TEST
    extern esp_err_t session_test_on_send_json(const char *json, size_t len) __attribute__((weak));
    if (session_test_on_send_json != NULL) {
        return session_test_on_send_json(json, len);
    }
    return ESP_OK;
#else
    return session_adapter_send_json(json, len);
#endif
}

static esp_err_t session_set_downlink_enabled(bool enabled)
{
#ifdef SESSION_HOST_TEST
    extern esp_err_t session_test_on_downlink_enabled(bool enabled) __attribute__((weak));
    if (session_test_on_downlink_enabled != NULL) {
        return session_test_on_downlink_enabled(enabled);
    }
    return ESP_OK;
#else
#ifdef ESP_PLATFORM
    return session_adapter_set_downlink_enabled(enabled);
#else
    return session_adapter_set_downlink_enabled != NULL ?
        session_adapter_set_downlink_enabled(enabled) : ESP_OK;
#endif
#endif
}

static void session_set_voice_input(bool open)
{
    if (!open && (s_session.audio_publish_enabled || s_session.streaming_enabled)) {
        (void)session_set_audio_publish(false);
    }

    if (s_session.voice_input_open == open) {
        return;
    }

    s_session.voice_input_open = open;

    esp_err_t ret;
#ifdef SESSION_HOST_TEST
    extern esp_err_t session_test_on_voice_activity_enabled(bool enabled) __attribute__((weak));
    ret = session_test_on_voice_activity_enabled != NULL ?
        session_test_on_voice_activity_enabled(open) : ESP_OK;
#else
#ifdef ESP_PLATFORM
    ret = session_adapter_set_voice_activity_enabled(open);
#else
    ret = session_adapter_set_voice_activity_enabled != NULL ?
        session_adapter_set_voice_activity_enabled(open) : ESP_OK;
#endif
#endif
#ifdef ESP_PLATFORM
    if (ret != ESP_OK) {
        ESP_LOGW(TAG,
                 "SESSION_VOICE_ACTIVITY enabled=%d ret=%s",
                 open ? 1 : 0,
                 esp_err_to_name(ret));
    }
#else
    (void)ret;
#endif
}

static esp_err_t session_apply_publish(bool enabled)
{
#ifdef SESSION_HOST_TEST
    extern void session_test_on_streaming_enabled(bool enabled);
    session_test_on_streaming_enabled(enabled);
    return ESP_OK;
#else
    return session_adapter_set_audio_publish_enabled(enabled);
#endif
}

static esp_err_t session_apply_prefix(void)
{
#ifdef SESSION_HOST_TEST
    extern esp_err_t session_test_on_voice_prefix(void) __attribute__((weak));
    return session_test_on_voice_prefix != NULL ? session_test_on_voice_prefix() : ESP_OK;
#else
#ifdef ESP_PLATFORM
    return session_adapter_publish_voice_prefix();
#else
    return session_adapter_publish_voice_prefix != NULL ?
        session_adapter_publish_voice_prefix() : ESP_OK;
#endif
#endif
}

static void session_clear_downlink(void)
{
#ifdef SESSION_HOST_TEST
    extern void session_test_on_downlink_clear(void) __attribute__((weak));
    if (session_test_on_downlink_clear != NULL) {
        session_test_on_downlink_clear();
    }
#else
    (void)session_adapter_clear_downlink();
#endif
}

static esp_err_t session_clear_uplink(void)
{
#ifdef SESSION_HOST_TEST
    extern esp_err_t session_test_on_uplink_clear(void) __attribute__((weak));
    return session_test_on_uplink_clear != NULL ?
        session_test_on_uplink_clear() : ESP_OK;
#else
#ifdef ESP_PLATFORM
    return session_adapter_clear_uplink();
#else
    return session_adapter_clear_uplink != NULL ?
        session_adapter_clear_uplink() : ESP_OK;
#endif
#endif
}

static esp_err_t session_interrupt_downlink(void)
{
#ifdef SESSION_HOST_TEST
    extern void session_test_on_downlink_clear(void) __attribute__((weak));
    if (session_test_on_downlink_clear != NULL) {
        session_test_on_downlink_clear();
    }
    return ESP_OK;
#else
#ifdef ESP_PLATFORM
    return session_adapter_interrupt_downlink();
#else
    return session_adapter_interrupt_downlink != NULL ?
        session_adapter_interrupt_downlink() : ESP_OK;
#endif
#endif
}

static esp_err_t session_read_output(session_output_snapshot_t *out)
{
    if (out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    *out = (session_output_snapshot_t){0};
#ifdef SESSION_HOST_TEST
    extern esp_err_t session_test_get_output_snapshot(session_output_snapshot_t *out) __attribute__((weak));
    return session_test_get_output_snapshot != NULL ?
        session_test_get_output_snapshot(out) : ESP_OK;
#else
#ifdef ESP_PLATFORM
    return session_adapter_get_output_snapshot(out);
#else
    return session_adapter_get_output_snapshot != NULL ?
        session_adapter_get_output_snapshot(out) : ESP_OK;
#endif
#endif
}

static esp_err_t session_sync_output(bool notify_if_changed)
{
    if (!s_session.session_active) {
        return ESP_OK;
    }

    session_output_snapshot_t output;
    esp_err_t ret = session_read_output(&output);
    if (ret != ESP_OK) {
        return ret;
    }

    bool notify_changed =
        s_session.output_playback_active != output.playback_active;
    s_session.output_playback_active = output.playback_active;
    s_session.output_backlog_ms = output.backlog_ms;

    if (s_session.output_pending_done &&
        !s_session.output_playback_active &&
        s_session.output_backlog_ms == 0) {
        s_session.output_pending_done = false;
        s_session.output_context_active = false;
        s_session.state = SESSION_STATE_LISTENING;
        session_set_voice_input(true);
        notify_changed = true;
    }

    if (notify_changed && notify_if_changed) {
        session_notify_update();
    }
    return ESP_OK;
}

static esp_err_t session_close_timeout(void)
{
    esp_err_t ret = ESP_OK;
    if (s_session.session_active) {
        extern esp_err_t protocol_build_session_close(const char *session_id,
                                                      const char *trace_id,
                                                      const char *reason,
                                                      char *out,
                                                      size_t out_size,
                                                      size_t *out_len) __attribute__((weak));
        if (protocol_build_session_close != NULL) {
            char close_json[PROTOCOL_JSON_MAX_LEN];
            size_t close_len = 0;
            ret = protocol_build_session_close(s_session.session_id,
                                               "server_message_timeout",
                                               "server_message_timeout",
                                               close_json,
                                               sizeof(close_json),
                                               &close_len);
            if (ret == ESP_OK) {
                ret = session_send_json(close_json, close_len);
            }
        }
    }
    session_set_voice_input(false);
    if (s_session.audio_publish_enabled || s_session.streaming_enabled) {
        esp_err_t stream_ret = session_set_audio_publish(false);
        if (ret == ESP_OK) {
            ret = stream_ret;
        }
    }
    session_reset_snapshot();
    session_notify_update();
    return ret;
}

static esp_err_t session_send_mismatch(const char *session_id)
{
    extern esp_err_t protocol_build_error(const protocol_error_t *error,
                                          const char *session_id,
                                          const char *turn_id,
                                          const char *trace_id,
                                          char *out,
                                          size_t out_size,
                                          size_t *out_len) __attribute__((weak));
    if (protocol_build_error == NULL) {
        return ESP_OK;
    }

    protocol_error_t error = {
        .retryable = false,
    };
    snprintf(error.code, sizeof(error.code), "%s", "session_id_mismatch");
    snprintf(error.message, sizeof(error.message), "%s", "session id mismatch");
    snprintf(error.scope, sizeof(error.scope), "%s", "session");

    char json[PROTOCOL_JSON_MAX_LEN];
    size_t json_len = 0;
    esp_err_t ret = protocol_build_error(&error,
                                         session_id,
                                         NULL,
                                         "session_id_mismatch",
                                         json,
                                         sizeof(json),
                                         &json_len);
    if (ret != ESP_OK) {
        return ret;
    }
    return session_send_json(json, json_len);
}

static esp_err_t session_close_local(esp_err_t reason)
{
    esp_err_t ret = ESP_OK;
#ifdef SESSION_ENABLE_WORKER
    session_stop_worker();
#endif
    session_set_voice_input(false);
    if (s_session.audio_publish_enabled || s_session.streaming_enabled) {
        esp_err_t stream_ret = session_set_audio_publish(false);
        if (ret == ESP_OK) {
            ret = stream_ret;
        }
    }
#ifndef SESSION_HOST_TEST
    esp_err_t downlink_ret = session_adapter_stop_downlink();
    if (ret == ESP_OK) {
        ret = downlink_ret;
    }
    esp_err_t close_ret = session_adapter_close_transport();
    if (ret == ESP_OK) {
        ret = close_ret;
    }
#endif
    (void)reason;
    session_reset_snapshot();
    session_notify_update();
    return ret;
}

static void session_notify_update(void)
{
    if (s_session_update_cb != NULL) {
        s_session_update_cb(s_session_update_ctx);
    }
}

#ifdef SESSION_ENABLE_WORKER
static esp_err_t session_start_worker(void)
{
    if (s_session_worker_task != NULL) {
        return ESP_OK;
    }
    s_session_worker_running = true;
    BaseType_t ret = xTaskCreate(session_worker_task,
                                 "session_worker",
                                 SESSION_WORKER_STACK_SIZE,
                                 NULL,
                                 SESSION_WORKER_PRIORITY,
                                 &s_session_worker_task);
    if (ret != pdPASS) {
        s_session_worker_running = false;
        s_session_worker_task = NULL;
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

static void session_stop_worker(void)
{
    s_session_worker_running = false;
    TaskHandle_t worker = s_session_worker_task;
    if (worker != NULL && worker != xTaskGetCurrentTaskHandle()) {
        for (uint32_t waited_ms = 0;
             waited_ms < SESSION_WORKER_STOP_WAIT_MS && s_session_worker_task != NULL;
             waited_ms += SESSION_WORKER_POLL_MS) {
            vTaskDelay(pdMS_TO_TICKS(SESSION_WORKER_POLL_MS));
        }
    }
}

static void session_worker_task(void *arg)
{
    (void)arg;
    while (s_session_worker_running) {
        session_ws_rx_item_t item = {0};
        esp_err_t ret = session_adapter_poll_websocket_rx(&item, SESSION_WORKER_POLL_MS);
        if (ret == ESP_OK) {
            (void)session_handle_websocket_rx(&item);
        } else if (ret != ESP_ERR_TIMEOUT) {
#ifdef ESP_PLATFORM
            ESP_LOGW(TAG, "SESSION_WORKER: poll ret=%s", esp_err_to_name(ret));
#endif
        }
        (void)session_poll_output_state();
    }
    s_session_worker_task = NULL;
    vTaskDelete(NULL);
}
#endif

static void session_reset_snapshot(void)
{
    s_session = (session_snapshot_t){
        .state = SESSION_STATE_IDLE,
        .last_error = ESP_OK,
    };
}
