#include "app_session_controller.h"

#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "ringbuf.h"
#include "session.h"
#include "sr_service.h"

#define APP_SESSION_RINGBUF_BLOCK_SIZE 1024
#define APP_SESSION_AUDIO_TX_BLOCKS    32
#define APP_SESSION_AUDIO_RX_BLOCKS    32
#define APP_SESSION_SERVER_TIMEOUT_MS  60000U
#define APP_SESSION_JSON_QUEUE_LEN     8U

typedef struct {
    bool initialized;
    bool ai_active;
    bool sr_started;
    bool session_started;
    char client_id[64];
    char websocket_uri[128];
    ringbuf_handle_t audio_tx_ringbuf;
    ringbuf_handle_t audio_rx_ringbuf;
    app_session_event_cb_t event_cb;
    void *event_ctx;
} app_session_controller_t;

static const char *TAG = "app_session";
static app_session_controller_t s_session_ctrl;

static void notify_app(app_session_event_t event)
{
    if (s_session_ctrl.event_cb != NULL) {
        s_session_ctrl.event_cb(event, s_session_ctrl.event_ctx);
    }
}

static void on_sr_event(sr_service_event_t event, void *ctx)
{
    (void)ctx;

    switch (event) {
    case SR_SERVICE_EVENT_WAKE_WORD:
        ESP_LOGI(TAG, "wake word detected");
        notify_app(APP_SESSION_EVENT_WAKE);
        break;

    case SR_SERVICE_EVENT_ERROR:
        ESP_LOGW(TAG, "sr service error");
        notify_app(APP_SESSION_EVENT_ERROR);
        break;

    default:
        break;
    }
}

static void on_session_update(void *ctx)
{
    (void)ctx;
    session_snapshot_t snap = session_get_snapshot();
    if (!snap.session_active && snap.state == SESSION_STATE_IDLE) {
        s_session_ctrl.session_started = false;
    }
    notify_app(APP_SESSION_EVENT_UPDATED);
}

static esp_err_t ensure_ringbufs(void)
{
    if (s_session_ctrl.audio_tx_ringbuf == NULL) {
        s_session_ctrl.audio_tx_ringbuf = rb_create(APP_SESSION_RINGBUF_BLOCK_SIZE,
                                                    APP_SESSION_AUDIO_TX_BLOCKS);
        if (s_session_ctrl.audio_tx_ringbuf == NULL) {
            return ESP_ERR_NO_MEM;
        }
    }

    if (s_session_ctrl.audio_rx_ringbuf == NULL) {
        s_session_ctrl.audio_rx_ringbuf = rb_create(APP_SESSION_RINGBUF_BLOCK_SIZE,
                                                    APP_SESSION_AUDIO_RX_BLOCKS);
        if (s_session_ctrl.audio_rx_ringbuf == NULL) {
            return ESP_ERR_NO_MEM;
        }
    }

    return ESP_OK;
}

static void destroy_ringbufs(void)
{
    if (s_session_ctrl.audio_tx_ringbuf != NULL) {
        rb_destroy(s_session_ctrl.audio_tx_ringbuf);
        s_session_ctrl.audio_tx_ringbuf = NULL;
    }
    if (s_session_ctrl.audio_rx_ringbuf != NULL) {
        rb_destroy(s_session_ctrl.audio_rx_ringbuf);
        s_session_ctrl.audio_rx_ringbuf = NULL;
    }
}

esp_err_t app_session_controller_init(const app_session_controller_config_t *config)
{
    if (config == NULL || config->client_id == NULL || config->websocket_uri == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    memset(&s_session_ctrl, 0, sizeof(s_session_ctrl));
    snprintf(s_session_ctrl.client_id, sizeof(s_session_ctrl.client_id), "%s", config->client_id);
    snprintf(s_session_ctrl.websocket_uri, sizeof(s_session_ctrl.websocket_uri), "%s", config->websocket_uri);
    s_session_ctrl.event_cb = config->event_cb;
    s_session_ctrl.event_ctx = config->event_ctx;

    esp_err_t ret = ensure_ringbufs();
    if (ret != ESP_OK) {
        destroy_ringbufs();
        return ret;
    }

    sr_service_config_t sr_config;
    sr_service_config_init_defaults(&sr_config);
    sr_config.audio_tx_ringbuf = s_session_ctrl.audio_tx_ringbuf;
    sr_config.enable_wake_word = true;
    sr_config.start_active = false;

    ret = sr_service_start(&sr_config, on_sr_event, NULL);
    if (ret != ESP_OK) {
        destroy_ringbufs();
        return ret;
    }

    s_session_ctrl.sr_started = true;
    s_session_ctrl.initialized = true;
    ESP_LOGI(TAG, "session controller init ok");
    return ESP_OK;
}

esp_err_t app_session_controller_activate(void)
{
    if (!s_session_ctrl.initialized || !s_session_ctrl.sr_started) {
        return ESP_ERR_INVALID_STATE;
    }
    if (s_session_ctrl.ai_active) {
        return ESP_OK;
    }

    esp_err_t ret = sr_service_set_active(true);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "SR activate failed: %s", esp_err_to_name(ret));
        return ret;
    }

    s_session_ctrl.ai_active = true;
    ESP_LOGI(TAG, "AI activate: SR active");
    return ESP_OK;
}

esp_err_t app_session_controller_start(void)
{
    if (!s_session_ctrl.initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    if (s_session_ctrl.session_started) {
        return ESP_OK;
    }

    (void)rb_reset(s_session_ctrl.audio_tx_ringbuf);
    (void)rb_reset(s_session_ctrl.audio_rx_ringbuf);

    session_config_t session_config = {
        .client_id = s_session_ctrl.client_id,
        .websocket_uri = s_session_ctrl.websocket_uri,
        .audio_tx_ringbuf = s_session_ctrl.audio_tx_ringbuf,
        .audio_rx_ringbuf = s_session_ctrl.audio_rx_ringbuf,
        .server_message_timeout_ms = APP_SESSION_SERVER_TIMEOUT_MS,
        .json_queue_len = APP_SESSION_JSON_QUEUE_LEN,
        .update_cb = on_session_update,
        .update_ctx = NULL,
    };

    esp_err_t ret = session_start(&session_config);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "session start failed: %s", esp_err_to_name(ret));
        notify_app(APP_SESSION_EVENT_ERROR);
        return ret;
    }

    s_session_ctrl.session_started = true;
    s_session_ctrl.ai_active = true;
    ESP_LOGI(TAG, "session start ok");
    return ESP_OK;
}

esp_err_t app_session_controller_stop(void)
{
    if (!s_session_ctrl.initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    esp_err_t ret = session_stop_with_reason("user_exit");
    esp_err_t sr_ret = sr_service_set_active(false);
    if (ret == ESP_OK) {
        ret = sr_ret;
    }
    if (sr_ret != ESP_OK) {
        ESP_LOGW(TAG, "SR deactivate failed: %s", esp_err_to_name(sr_ret));
    }
    s_session_ctrl.ai_active = false;
    s_session_ctrl.session_started = false;
    notify_app(APP_SESSION_EVENT_UPDATED);
    ESP_LOGI(TAG, "session stop ret=%s", esp_err_to_name(ret));
    return ret;
}

bool app_session_controller_is_active(void)
{
    session_snapshot_t snap = session_get_snapshot();
    return s_session_ctrl.session_started || snap.session_active || snap.state != SESSION_STATE_IDLE;
}

bool app_session_controller_is_ai_active(void)
{
    return s_session_ctrl.ai_active;
}

void app_session_controller_get_ai_model(app_ai_model_t *out)
{
    if (out == NULL) {
        return;
    }

    session_snapshot_t snap = session_get_snapshot();
    memset(out, 0, sizeof(*out));
    out->active = snap.session_active || snap.state != SESSION_STATE_IDLE;

    switch (snap.state) {
    case SESSION_STATE_LISTENING:
        out->state = APP_AI_STATE_LISTENING;
        snprintf(out->text, sizeof(out->text), "LISTENING...");
        break;
    case SESSION_STATE_THINKING:
        out->state = APP_AI_STATE_THINKING;
        snprintf(out->text, sizeof(out->text), "THINKING...");
        break;
    case SESSION_STATE_SPEAKING:
        out->state = APP_AI_STATE_SPEAKING;
        snprintf(out->text,
                 sizeof(out->text),
                 "%s",
                 snap.output_text[0] != '\0' ? snap.output_text : "SPEAKING...");
        break;
    case SESSION_STATE_ERROR:
        out->state = APP_AI_STATE_ERROR;
        snprintf(out->text, sizeof(out->text), "AI ERROR");
        break;
    case SESSION_STATE_IDLE:
    default:
        out->state = APP_AI_STATE_IDLE;
        break;
    }
}
