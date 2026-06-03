#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "protocol.h"
#include "ringbuf.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    SESSION_STATE_IDLE = 0,
    SESSION_STATE_LISTENING,
    SESSION_STATE_THINKING,
    SESSION_STATE_SPEAKING,
    SESSION_STATE_ERROR,
} session_state_t;

typedef void (*session_update_cb_t)(void *ctx);

typedef struct {
    const char *client_id;
    const char *websocket_uri;
    ringbuf_handle_t audio_tx_ringbuf;
    ringbuf_handle_t audio_rx_ringbuf;
    uint32_t server_message_timeout_ms;
    uint32_t json_queue_len;
    session_update_cb_t update_cb;
    void *update_ctx;
} session_config_t;

typedef struct {
    session_state_t state;
    bool session_active;
    bool wake_sent;
    bool voice_input_open;
    bool audio_publish_enabled;
    bool streaming_enabled;
    bool output_context_active;
    bool output_playback_active;
    bool output_pending_done;
    uint32_t output_backlog_ms;
    char session_id[PROTOCOL_ID_MAX_LEN];
    char active_turn_id[PROTOCOL_ID_MAX_LEN];
    char input_text[PROTOCOL_TEXT_MAX_LEN];
    char output_text[PROTOCOL_TEXT_MAX_LEN];
    esp_err_t last_error;
} session_snapshot_t;

typedef struct {
    bool playback_active;
    uint32_t backlog_ms;
} session_output_snapshot_t;

typedef enum {
    SESSION_WS_RX_JSON = 0,
    SESSION_WS_RX_CLOSED,
    SESSION_WS_RX_ERROR,
    SESSION_WS_RX_IDLE_TIMEOUT,
} session_ws_rx_type_t;

typedef struct {
    session_ws_rx_type_t type;
    esp_err_t error;
    size_t len;
    char data[PROTOCOL_JSON_MAX_LEN];
} session_ws_rx_item_t;

esp_err_t session_start(const session_config_t *config);
esp_err_t session_stop(void);
esp_err_t session_stop_with_reason(const char *reason);
esp_err_t session_handle_voice_activity_start(void);
esp_err_t session_handle_voice_activity_end(void);
esp_err_t session_set_output_ducking(bool enabled);
esp_err_t session_terminate_turn(const char *reason);
esp_err_t session_poll_output_state(void);
esp_err_t session_handle_websocket_rx(const session_ws_rx_item_t *item);
session_snapshot_t session_get_snapshot(void);

#ifdef SESSION_HOST_TEST
void session_test_reset(void);
esp_err_t session_test_set_audio_publish(bool enabled);
esp_err_t session_test_feed_json(const char *json);
esp_err_t session_test_feed_idle_timeout(void);
esp_err_t session_test_feed_websocket_rx(const session_ws_rx_item_t *item);
#endif

#ifdef __cplusplus
}
#endif
