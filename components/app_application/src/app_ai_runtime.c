#include "app_ai_runtime.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/netdb.h"
#include "lwip/sockets.h"
#include "ringbuf.h"
#include "session.h"
#include "sr_service.h"

#define APP_AI_RUNTIME_RINGBUF_BLOCK_SIZE 1024
#define APP_AI_RUNTIME_AUDIO_TX_BLOCKS    128
#define APP_AI_RUNTIME_AUDIO_RX_BLOCKS    256
#define APP_AI_RUNTIME_SERVER_TIMEOUT_MS  60000U
#define APP_AI_RUNTIME_JSON_QUEUE_LEN     8U
#define APP_AI_RUNTIME_GATEWAY_PROBE_TIMEOUT_MS 800U
#define APP_AI_RUNTIME_GATEWAY_PROBE_STACK_SIZE 4096U
#define APP_AI_RUNTIME_GATEWAY_PROBE_PRIORITY   4U
#define APP_AI_THINKING_PREFIX         "THINKING: "
#define APP_AI_THINKING_PREFIX_LEN     (sizeof(APP_AI_THINKING_PREFIX) - 1U)
#define APP_AI_RUNTIME_OUTPUT_TEXT_QUEUE_LEN 8U
#define APP_AI_RUNTIME_PCM_BYTES_PER_MS       32U
#define APP_AI_RUNTIME_TEXT_DELAY_MARGIN_MS   120U
#define APP_AI_RUNTIME_TEXT_MIN_INTERVAL_MS   900U

typedef struct {
    char text[APP_AI_TEXT_MAX_LEN];
    int64_t due_ms;
} app_ai_runtime_output_text_item_t;

typedef struct {
    bool initialized;
    bool ai_active;
    bool sr_started;
    bool session_started;
    char client_id[64];
    char websocket_uri[128];
    ringbuf_handle_t audio_tx_ringbuf;
    ringbuf_handle_t audio_rx_ringbuf;
    app_ai_runtime_event_cb_t event_cb;
    void *event_ctx;
    bool output_ducking;
    volatile app_ai_gateway_status_t gateway_status;
    TaskHandle_t gateway_probe_task;
    app_ai_runtime_output_text_item_t output_text_queue[APP_AI_RUNTIME_OUTPUT_TEXT_QUEUE_LEN];
    size_t output_text_queue_head;
    size_t output_text_queue_count;
    int64_t last_text_due_ms;
    char tracked_turn_id[PROTOCOL_ID_MAX_LEN];
    char last_queued_output_text[APP_AI_TEXT_MAX_LEN];
    char displayed_output_text[APP_AI_TEXT_MAX_LEN];
} app_ai_runtime_t;

static const char *TAG = "app_ai_runtime";
static app_ai_runtime_t s_ai_runtime;

static void gateway_probe_task(void *arg);
static esp_err_t probe_gateway_tcp(const char *uri);
static esp_err_t parse_gateway_uri(const char *uri, char *host, size_t host_size, uint16_t *port);
static esp_err_t connect_with_timeout(const struct addrinfo *addr, uint32_t timeout_ms);
static void output_text_queue_clear(void);
static void output_text_queue_drop_oldest(void);
static void output_text_queue_sync(const session_snapshot_t *snap);

static int64_t app_ai_runtime_now_ms(void)
{
    return esp_timer_get_time() / 1000;
}

static void output_text_queue_clear(void)
{
    memset(s_ai_runtime.output_text_queue, 0, sizeof(s_ai_runtime.output_text_queue));
    s_ai_runtime.output_text_queue_head = 0;
    s_ai_runtime.output_text_queue_count = 0;
    s_ai_runtime.last_text_due_ms = 0;
    s_ai_runtime.last_queued_output_text[0] = '\0';
    s_ai_runtime.displayed_output_text[0] = '\0';
}

static void output_text_queue_drop_oldest(void)
{
    if (s_ai_runtime.output_text_queue_count == 0) {
        return;
    }
    s_ai_runtime.output_text_queue_head =
        (s_ai_runtime.output_text_queue_head + 1U) % APP_AI_RUNTIME_OUTPUT_TEXT_QUEUE_LEN;
    s_ai_runtime.output_text_queue_count--;
}

static void output_text_queue_push(const char *text)
{
    if (text == NULL || text[0] == '\0') {
        return;
    }

    int queued_bytes = rb_bytes_filled(s_ai_runtime.audio_rx_ringbuf);
    if (queued_bytes < 0) {
        queued_bytes = 0;
    }
    const uint32_t backlog_ms = (uint32_t)queued_bytes / APP_AI_RUNTIME_PCM_BYTES_PER_MS;
    const int64_t now_ms = app_ai_runtime_now_ms();
    int64_t due_ms = now_ms + backlog_ms + APP_AI_RUNTIME_TEXT_DELAY_MARGIN_MS;
    const int64_t min_due_ms =
        s_ai_runtime.last_text_due_ms + APP_AI_RUNTIME_TEXT_MIN_INTERVAL_MS;
    if (due_ms < min_due_ms) {
        due_ms = min_due_ms;
    }

    if (s_ai_runtime.output_text_queue_count == APP_AI_RUNTIME_OUTPUT_TEXT_QUEUE_LEN) {
        output_text_queue_drop_oldest();
    }

    const size_t tail =
        (s_ai_runtime.output_text_queue_head + s_ai_runtime.output_text_queue_count) %
        APP_AI_RUNTIME_OUTPUT_TEXT_QUEUE_LEN;
    snprintf(s_ai_runtime.output_text_queue[tail].text,
             sizeof(s_ai_runtime.output_text_queue[tail].text),
             "%s",
             text);
    s_ai_runtime.output_text_queue[tail].due_ms = due_ms;
    s_ai_runtime.output_text_queue_count++;
    s_ai_runtime.last_text_due_ms = due_ms;
    snprintf(s_ai_runtime.last_queued_output_text,
             sizeof(s_ai_runtime.last_queued_output_text),
             "%s",
             text);
}

static void output_text_queue_sync(const session_snapshot_t *snap)
{
    if (snap == NULL) {
        return;
    }

    if (!snap->session_active || snap->state == SESSION_STATE_IDLE ||
        snap->state == SESSION_STATE_ERROR) {
        output_text_queue_clear();
        s_ai_runtime.tracked_turn_id[0] = '\0';
        return;
    }

    if (strcmp(s_ai_runtime.tracked_turn_id, snap->active_turn_id) != 0) {
        output_text_queue_clear();
        snprintf(s_ai_runtime.tracked_turn_id,
                 sizeof(s_ai_runtime.tracked_turn_id),
                 "%s",
                 snap->active_turn_id);
    }

    if (!snap->output_context_active && !snap->output_pending_done) {
        output_text_queue_clear();
        return;
    }

    if (snap->output_text[0] != '\0' &&
        strcmp(s_ai_runtime.last_queued_output_text, snap->output_text) != 0) {
        output_text_queue_push(snap->output_text);
    }
}

static bool output_text_publish_due(void)
{
    bool changed = false;
    const int64_t now_ms = app_ai_runtime_now_ms();

    while (s_ai_runtime.output_text_queue_count > 0) {
        app_ai_runtime_output_text_item_t *item =
            &s_ai_runtime.output_text_queue[s_ai_runtime.output_text_queue_head];
        if (item->due_ms > now_ms) {
            break;
        }
        if (strcmp(s_ai_runtime.displayed_output_text, item->text) != 0) {
            snprintf(s_ai_runtime.displayed_output_text,
                     sizeof(s_ai_runtime.displayed_output_text),
                     "%s",
                     item->text);
            changed = true;
        }
        output_text_queue_drop_oldest();
    }
    return changed;
}

static void notify_app(app_ai_runtime_event_t event)
{
    if (s_ai_runtime.event_cb != NULL) {
        s_ai_runtime.event_cb(event, s_ai_runtime.event_ctx);
    }
}

static void set_output_ducking(bool enabled)
{
    if (s_ai_runtime.output_ducking == enabled) {
        return;
    }

    session_snapshot_t snap = session_get_snapshot();
    esp_err_t ret = session_set_output_ducking(enabled);
    ESP_LOGI(TAG,
             "SESSION_DUCK request enabled=%d ret=%s state=%d output_active=%d",
             enabled ? 1 : 0,
             esp_err_to_name(ret),
             snap.state,
             snap.output_context_active ? 1 : 0);
    if (ret == ESP_OK || !enabled) {
        s_ai_runtime.output_ducking = enabled;
    }
}

static void reset_session_runtime(void)
{
    set_output_ducking(false);
    output_text_queue_clear();
    s_ai_runtime.tracked_turn_id[0] = '\0';
    s_ai_runtime.session_started = false;

    if (s_ai_runtime.audio_tx_ringbuf != NULL) {
        (void)rb_reset(s_ai_runtime.audio_tx_ringbuf);
    }
    if (s_ai_runtime.audio_rx_ringbuf != NULL) {
        (void)rb_reset(s_ai_runtime.audio_rx_ringbuf);
    }
}

static void reset_ai_runtime(bool deactivate_sr)
{
    reset_session_runtime();
    s_ai_runtime.ai_active = false;

    if (deactivate_sr && s_ai_runtime.sr_started) {
        esp_err_t sr_ret = sr_service_set_active(false);
        if (sr_ret != ESP_OK) {
            ESP_LOGW(TAG, "SR deactivate failed: %s", esp_err_to_name(sr_ret));
        }
    }

    ESP_LOGI(TAG, "AI runtime reset");
}

static void on_sr_event(sr_service_event_t event, void *ctx)
{
    (void)ctx;

    switch (event) {
    case SR_SERVICE_EVENT_WAKE_WORD:
        ESP_LOGI(TAG, "wake word detected");
        notify_app(APP_AI_RUNTIME_EVENT_WAKE);
        break;

    case SR_SERVICE_EVENT_ERROR:
        ESP_LOGW(TAG, "sr service error");
        set_output_ducking(false);
        notify_app(APP_AI_RUNTIME_EVENT_ERROR);
        break;

    case SR_SERVICE_EVENT_VOICE_ACTIVITY_START:
        (void)session_handle_voice_activity_start();
        break;

    case SR_SERVICE_EVENT_VOICE_ACTIVITY_END:
        (void)session_handle_voice_activity_end();
        break;

    default:
        break;
    }
}

static void on_session_update(void *ctx)
{
    (void)ctx;
    session_snapshot_t snap = session_get_snapshot();
    output_text_queue_sync(&snap);
    if (snap.state == SESSION_STATE_IDLE && !snap.session_active) {
        reset_ai_runtime(true);
    }
    if (snap.state != SESSION_STATE_SPEAKING || !snap.output_context_active) {
        set_output_ducking(false);
    }
    notify_app(APP_AI_RUNTIME_EVENT_UPDATED);
}

static esp_err_t ensure_ringbufs(void)
{
    if (s_ai_runtime.audio_tx_ringbuf == NULL) {
        s_ai_runtime.audio_tx_ringbuf = rb_create(APP_AI_RUNTIME_RINGBUF_BLOCK_SIZE,
                                                    APP_AI_RUNTIME_AUDIO_TX_BLOCKS);
        if (s_ai_runtime.audio_tx_ringbuf == NULL) {
            return ESP_ERR_NO_MEM;
        }
    }

    if (s_ai_runtime.audio_rx_ringbuf == NULL) {
        s_ai_runtime.audio_rx_ringbuf = rb_create(APP_AI_RUNTIME_RINGBUF_BLOCK_SIZE,
                                                    APP_AI_RUNTIME_AUDIO_RX_BLOCKS);
        if (s_ai_runtime.audio_rx_ringbuf == NULL) {
            return ESP_ERR_NO_MEM;
        }
    }

    return ESP_OK;
}

static void destroy_ringbufs(void)
{
    if (s_ai_runtime.audio_tx_ringbuf != NULL) {
        rb_destroy(s_ai_runtime.audio_tx_ringbuf);
        s_ai_runtime.audio_tx_ringbuf = NULL;
    }
    if (s_ai_runtime.audio_rx_ringbuf != NULL) {
        rb_destroy(s_ai_runtime.audio_rx_ringbuf);
        s_ai_runtime.audio_rx_ringbuf = NULL;
    }
}

esp_err_t app_ai_runtime_init(const app_ai_runtime_config_t *config)
{
    if (config == NULL || config->client_id == NULL || config->websocket_uri == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    memset(&s_ai_runtime, 0, sizeof(s_ai_runtime));
    snprintf(s_ai_runtime.client_id, sizeof(s_ai_runtime.client_id), "%s", config->client_id);
    snprintf(s_ai_runtime.websocket_uri, sizeof(s_ai_runtime.websocket_uri), "%s", config->websocket_uri);
    s_ai_runtime.event_cb = config->event_cb;
    s_ai_runtime.event_ctx = config->event_ctx;

    esp_err_t ret = ensure_ringbufs();
    if (ret != ESP_OK) {
        destroy_ringbufs();
        return ret;
    }

    sr_service_config_t sr_config;
    sr_service_config_init_defaults(&sr_config);
    sr_config.audio_tx_ringbuf = s_ai_runtime.audio_tx_ringbuf;
    sr_config.enable_wake_word = true;
    sr_config.start_active = false;

    ret = sr_service_start(&sr_config, on_sr_event, NULL);
    if (ret != ESP_OK) {
        destroy_ringbufs();
        return ret;
    }

    s_ai_runtime.sr_started = true;
    s_ai_runtime.initialized = true;
    ESP_LOGI(TAG, "AI runtime init ok");
    return ESP_OK;
}

esp_err_t app_ai_runtime_probe_gateway_async(void)
{
    if (!s_ai_runtime.initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    if (s_ai_runtime.gateway_status == APP_AI_GATEWAY_CHECKING ||
        s_ai_runtime.gateway_probe_task != NULL) {
        return ESP_OK;
    }

    s_ai_runtime.gateway_status = APP_AI_GATEWAY_CHECKING;
    notify_app(APP_AI_RUNTIME_EVENT_GATEWAY_UPDATED);

    BaseType_t ok = xTaskCreate(gateway_probe_task,
                                "gateway_probe",
                                APP_AI_RUNTIME_GATEWAY_PROBE_STACK_SIZE,
                                NULL,
                                APP_AI_RUNTIME_GATEWAY_PROBE_PRIORITY,
                                &s_ai_runtime.gateway_probe_task);
    if (ok != pdPASS) {
        s_ai_runtime.gateway_probe_task = NULL;
        s_ai_runtime.gateway_status = APP_AI_GATEWAY_UNKNOWN;
        notify_app(APP_AI_RUNTIME_EVENT_GATEWAY_UPDATED);
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

app_ai_gateway_status_t app_ai_runtime_get_gateway_status(void)
{
    return s_ai_runtime.gateway_status;
}

esp_err_t app_ai_runtime_activate(void)
{
    if (!s_ai_runtime.initialized || !s_ai_runtime.sr_started) {
        return ESP_ERR_INVALID_STATE;
    }
    if (s_ai_runtime.ai_active) {
        return ESP_OK;
    }

    reset_session_runtime();

    esp_err_t ret = sr_service_set_active(true);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "SR activate failed: %s", esp_err_to_name(ret));
        return ret;
    }

    s_ai_runtime.ai_active = true;
    ESP_LOGI(TAG, "AI activate: SR active");
    return ESP_OK;
}

esp_err_t app_ai_runtime_start(void)
{
    if (!s_ai_runtime.initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    if (s_ai_runtime.session_started) {
        return ESP_OK;
    }

    reset_session_runtime();

    session_config_t session_config = {
        .client_id = s_ai_runtime.client_id,
        .websocket_uri = s_ai_runtime.websocket_uri,
        .audio_tx_ringbuf = s_ai_runtime.audio_tx_ringbuf,
        .audio_rx_ringbuf = s_ai_runtime.audio_rx_ringbuf,
        .server_message_timeout_ms = APP_AI_RUNTIME_SERVER_TIMEOUT_MS,
        .json_queue_len = APP_AI_RUNTIME_JSON_QUEUE_LEN,
        .update_cb = on_session_update,
        .update_ctx = NULL,
    };

    esp_err_t ret = session_start(&session_config);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "session start failed: %s", esp_err_to_name(ret));
        reset_ai_runtime(true);
        notify_app(APP_AI_RUNTIME_EVENT_ERROR);
        return ret;
    }

    s_ai_runtime.session_started = true;
    s_ai_runtime.ai_active = true;
    ESP_LOGI(TAG, "session start ok");
    return ESP_OK;
}

esp_err_t app_ai_runtime_stop(void)
{
    if (!s_ai_runtime.initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    set_output_ducking(false);
    esp_err_t ret = session_stop_with_reason("user_exit");
    reset_ai_runtime(true);
    notify_app(APP_AI_RUNTIME_EVENT_UPDATED);
    ESP_LOGI(TAG, "session stop ret=%s", esp_err_to_name(ret));
    return ret;
}

esp_err_t app_ai_runtime_interrupt_output(void)
{
    if (!s_ai_runtime.initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    session_snapshot_t snap = session_get_snapshot();
    if (snap.state != SESSION_STATE_SPEAKING || !snap.output_context_active) {
        return ESP_ERR_INVALID_STATE;
    }

    set_output_ducking(false);
    output_text_queue_clear();

    esp_err_t ret = session_terminate_turn("key_click");
    notify_app(APP_AI_RUNTIME_EVENT_UPDATED);
    ESP_LOGI(TAG, "KEY output interrupt ret=%s", esp_err_to_name(ret));
    return ret;
}

bool app_ai_runtime_is_active(void)
{
    return s_ai_runtime.ai_active;
}

bool app_ai_runtime_has_active_session(void)
{
    session_snapshot_t snap = session_get_snapshot();
    return s_ai_runtime.session_started || snap.session_active || snap.state != SESSION_STATE_IDLE;
}

bool app_ai_runtime_poll(void)
{
    session_snapshot_t before = session_get_snapshot();
    esp_err_t ret = session_poll_output_state();
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "session output poll failed: %s", esp_err_to_name(ret));
    }

    session_snapshot_t after = session_get_snapshot();
    output_text_queue_sync(&after);
    const bool session_changed =
        before.state != after.state ||
        before.output_context_active != after.output_context_active ||
        before.output_playback_active != after.output_playback_active ||
        before.output_pending_done != after.output_pending_done;
    return session_changed || output_text_publish_due();
}

void app_ai_runtime_get_ai_model(app_ai_model_t *out)
{
    if (out == NULL) {
        return;
    }

    session_snapshot_t snap = session_get_snapshot();
    memset(out, 0, sizeof(*out));
    out->active = snap.session_active || snap.state != SESSION_STATE_IDLE;
    out->gateway_status = s_ai_runtime.gateway_status;

    switch (snap.state) {
    case SESSION_STATE_LISTENING:
        out->state = APP_AI_STATE_LISTENING;
        snprintf(out->text,
                 sizeof(out->text),
                 "%s",
                 snap.voice_input_open ? "LISTENING..." : "WAIT SESSION");
        break;
    case SESSION_STATE_THINKING:
        out->state = APP_AI_STATE_THINKING;
        if (snap.input_text[0] != '\0') {
            snprintf(out->text,
                     sizeof(out->text),
                     "%s%.*s",
                     APP_AI_THINKING_PREFIX,
                     (int)(sizeof(out->text) - APP_AI_THINKING_PREFIX_LEN - 1U),
                     snap.input_text);
        } else {
            snprintf(out->text, sizeof(out->text), "THINKING...");
        }
        break;
    case SESSION_STATE_SPEAKING:
        out->state = APP_AI_STATE_SPEAKING;
        snprintf(out->text,
                 sizeof(out->text),
                 "%s",
                 s_ai_runtime.displayed_output_text[0] != '\0' ?
                     s_ai_runtime.displayed_output_text : "SPEAKING...");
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

static void gateway_probe_task(void *arg)
{
    (void)arg;

    esp_err_t ret = probe_gateway_tcp(s_ai_runtime.websocket_uri);
    s_ai_runtime.gateway_status = ret == ESP_OK ? APP_AI_GATEWAY_ONLINE : APP_AI_GATEWAY_OFFLINE;
    ESP_LOGI(TAG,
             "gateway tcp probe uri=%s status=%d ret=%s",
             s_ai_runtime.websocket_uri,
             s_ai_runtime.gateway_status,
             esp_err_to_name(ret));

    s_ai_runtime.gateway_probe_task = NULL;
    notify_app(APP_AI_RUNTIME_EVENT_GATEWAY_UPDATED);
    vTaskDelete(NULL);
}

static esp_err_t probe_gateway_tcp(const char *uri)
{
    char host[128];
    uint16_t port = 0;
    esp_err_t ret = parse_gateway_uri(uri, host, sizeof(host), &port);
    if (ret != ESP_OK) {
        return ret;
    }

    char service[8];
    snprintf(service, sizeof(service), "%u", (unsigned)port);

    struct addrinfo hints = {
        .ai_family = AF_UNSPEC,
        .ai_socktype = SOCK_STREAM,
    };
    struct addrinfo *result = NULL;
    int gai = getaddrinfo(host, service, &hints, &result);
    if (gai != 0 || result == NULL) {
        return ESP_ERR_NOT_FOUND;
    }

    ret = ESP_ERR_TIMEOUT;
    for (const struct addrinfo *addr = result; addr != NULL; addr = addr->ai_next) {
        ret = connect_with_timeout(addr, APP_AI_RUNTIME_GATEWAY_PROBE_TIMEOUT_MS);
        if (ret == ESP_OK) {
            break;
        }
    }

    freeaddrinfo(result);
    return ret;
}

static esp_err_t parse_gateway_uri(const char *uri, char *host, size_t host_size, uint16_t *port)
{
    if (uri == NULL || host == NULL || host_size == 0 || port == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    const char *cursor = NULL;
    uint16_t default_port = 0;
    if (strncmp(uri, "ws://", 5) == 0) {
        cursor = uri + 5;
        default_port = 80;
    } else if (strncmp(uri, "wss://", 6) == 0) {
        cursor = uri + 6;
        default_port = 443;
    } else {
        return ESP_ERR_INVALID_ARG;
    }

    const char *path = strchr(cursor, '/');
    size_t host_port_len = path == NULL ? strlen(cursor) : (size_t)(path - cursor);
    if (host_port_len == 0) {
        return ESP_ERR_INVALID_ARG;
    }

    const char *colon = memchr(cursor, ':', host_port_len);
    size_t host_len = colon == NULL ? host_port_len : (size_t)(colon - cursor);
    if (host_len == 0 || host_len >= host_size) {
        return ESP_ERR_INVALID_ARG;
    }

    memcpy(host, cursor, host_len);
    host[host_len] = '\0';
    *port = default_port;

    if (colon != NULL) {
        char port_buf[8] = {0};
        size_t port_len = host_port_len - host_len - 1U;
        if (port_len == 0 || port_len >= sizeof(port_buf)) {
            return ESP_ERR_INVALID_ARG;
        }
        memcpy(port_buf, colon + 1, port_len);
        long parsed = strtol(port_buf, NULL, 10);
        if (parsed <= 0 || parsed > 65535) {
            return ESP_ERR_INVALID_ARG;
        }
        *port = (uint16_t)parsed;
    }

    return ESP_OK;
}

static esp_err_t connect_with_timeout(const struct addrinfo *addr, uint32_t timeout_ms)
{
    if (addr == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    int sock = socket(addr->ai_family, addr->ai_socktype, addr->ai_protocol);
    if (sock < 0) {
        return ESP_FAIL;
    }

    esp_err_t ret = ESP_ERR_TIMEOUT;
    int flags = fcntl(sock, F_GETFL, 0);
    if (flags >= 0) {
        (void)fcntl(sock, F_SETFL, flags | O_NONBLOCK);
    }

    int rc = connect(sock, addr->ai_addr, addr->ai_addrlen);
    if (rc == 0) {
        ret = ESP_OK;
    } else if (errno == EINPROGRESS) {
        fd_set write_set;
        FD_ZERO(&write_set);
        FD_SET(sock, &write_set);

        struct timeval timeout = {
            .tv_sec = (long)(timeout_ms / 1000U),
            .tv_usec = (long)((timeout_ms % 1000U) * 1000U),
        };
        rc = select(sock + 1, NULL, &write_set, NULL, &timeout);
        if (rc > 0 && FD_ISSET(sock, &write_set)) {
            int so_error = 0;
            socklen_t len = sizeof(so_error);
            if (getsockopt(sock, SOL_SOCKET, SO_ERROR, &so_error, &len) == 0 && so_error == 0) {
                ret = ESP_OK;
            } else {
                ret = ESP_FAIL;
            }
        }
    } else {
        ret = ESP_FAIL;
    }

    close(sock);
    return ret;
}
