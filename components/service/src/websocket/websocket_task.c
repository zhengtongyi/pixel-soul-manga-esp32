#include "websocket_task.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>

#include "esp_timer.h"
#include "esp_log.h"
#include "esp_transport.h"
#include "esp_transport_ssl.h"
#include "esp_transport_tcp.h"
#include "esp_transport_ws.h"
#include "freertos/task.h"

#define TAG "websocket_task"
#define WS_URI_MAX_HOST_LEN 128
#define WS_URI_MAX_PATH_LEN 128
#define WS_TX_AUDIO_LOG_INTERVAL_MS 500
#define WS_TX_AUDIO_LOG_BYTES       16000U
#define WS_RX_AUDIO_LOG_INTERVAL_MS 500
#define WS_RX_AUDIO_LOG_BYTES       32000U
#define WS_RX_AUDIO_WRITE_TIMEOUT_MS 100U

typedef enum {
    WEBSOCKET_FRAME_TEXT = 0,
    WEBSOCKET_FRAME_BINARY,
    WEBSOCKET_FRAME_BINARY_STREAMED,
    WEBSOCKET_FRAME_TIMEOUT,
    WEBSOCKET_FRAME_CLOSED,
    WEBSOCKET_FRAME_ERROR,
} websocket_frame_type_t;

typedef struct {
    websocket_frame_type_t type;
    esp_err_t error;
    size_t len;
    uint8_t *data;
} websocket_frame_t;

typedef struct {
    bool secure;
    char host[WS_URI_MAX_HOST_LEN];
    char path[WS_URI_MAX_PATH_LEN];
    int port;
} websocket_uri_t;

struct websocket_task {
    websocket_task_config_t config;
    websocket_state_t state;
    esp_err_t last_error;
    TaskHandle_t task_handle;
    esp_transport_handle_t parent_transport;
    esp_transport_handle_t ws_transport;
    uint8_t recv_buf[WEBSOCKET_TASK_RECV_BUFFER_SIZE];
    uint8_t audio_tx_buf[WEBSOCKET_TASK_AUDIO_BUFFER_SIZE];
    int64_t last_rx_frame_ms;
    int64_t last_tx_audio_log_ms;
    int64_t last_rx_audio_log_ms;
    uint32_t tx_audio_bytes;
    uint32_t tx_audio_frames;
    uint32_t tx_audio_last_log_bytes;
    uint32_t rx_audio_bytes;
    uint32_t rx_audio_frames;
    uint32_t rx_audio_last_log_bytes;
    volatile bool rx_audio_enabled;
};

static void websocket_task_main(void *arg);
static void websocket_wait_and_connect(websocket_task_t *task);
static void websocket_tx_queue_get(websocket_task_t *task);
static void websocket_audio_tx_ringbuf_get(websocket_task_t *task);
static void websocket_recv_once(websocket_task_t *task);
static esp_err_t websocket_connect(websocket_task_t *task);
static void websocket_close_and_disconnect(websocket_task_t *task, esp_err_t reason);
static void websocket_force_close(websocket_task_t *task);
static esp_err_t websocket_send_text(websocket_task_t *task, const char *data, size_t len);
static esp_err_t websocket_send_binary(websocket_task_t *task, const uint8_t *data, size_t len);
static esp_err_t websocket_recv_frame(websocket_task_t *task, websocket_frame_t *frame);
static esp_err_t websocket_write_rx_audio(websocket_task_t *task, const uint8_t *data, size_t len);
static void websocket_post_rx_json(websocket_task_t *task, const uint8_t *data, size_t len);
static void websocket_post_closed(websocket_task_t *task);
static void websocket_post_error(websocket_task_t *task, esp_err_t error);
static void websocket_post_rx_idle_timeout(websocket_task_t *task);
static int64_t websocket_now_ms(void);
static void websocket_note_tx_binary(websocket_task_t *task, size_t len, int tx_filled, int tx_available);
static void websocket_note_rx_frame(websocket_task_t *task);
static void websocket_maybe_post_rx_idle_timeout(websocket_task_t *task);
static esp_err_t parse_uri(const char *uri, websocket_uri_t *out);

esp_err_t websocket_task_create(websocket_task_t **out_task, const websocket_task_config_t *config)
{
    if (out_task == NULL || config == NULL || config->uri == NULL || config->tx_queue == NULL || config->rx_queue == NULL ||
        config->audio_tx_ringbuf == NULL || config->audio_rx_ringbuf == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    websocket_task_t *task = calloc(1, sizeof(*task));
    if (task == NULL) {
        return ESP_ERR_NO_MEM;
    }

    task->config = *config;
    task->config.connect_timeout_ms = config->connect_timeout_ms ? config->connect_timeout_ms : WEBSOCKET_TASK_CONNECT_TIMEOUT_MS;
    task->config.send_timeout_ms = config->send_timeout_ms ? config->send_timeout_ms : WEBSOCKET_TASK_SEND_TIMEOUT_MS;
    task->config.recv_timeout_ms = config->recv_timeout_ms ? config->recv_timeout_ms : WEBSOCKET_TASK_RECV_TIMEOUT_MS;
    task->config.rx_idle_timeout_ms = config->rx_idle_timeout_ms ? config->rx_idle_timeout_ms : WEBSOCKET_TASK_RX_IDLE_TIMEOUT_MS;
    task->config.audio_frames_per_loop = config->audio_frames_per_loop ? config->audio_frames_per_loop : WEBSOCKET_TASK_AUDIO_FRAMES_PER_LOOP;
    task->config.task_stack_size = config->task_stack_size ? config->task_stack_size : WEBSOCKET_TASK_DEFAULT_STACK_SIZE;
    task->config.task_priority = config->task_priority ? config->task_priority : WEBSOCKET_TASK_DEFAULT_PRIORITY;
    task->state = WS_STATE_DISCONNECTED;
    task->last_error = ESP_OK;
    task->rx_audio_enabled = true;

    *out_task = task;
    return ESP_OK;
}

void websocket_task_destroy(websocket_task_t *task)
{
    if (task == NULL) {
        return;
    }
    if (task->task_handle != NULL) {
        vTaskDelete(task->task_handle);
    }
    websocket_force_close(task);
    free(task);
}

esp_err_t websocket_task_start(websocket_task_t *task)
{
    if (task == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (task->task_handle != NULL) {
        return ESP_OK;
    }
    BaseType_t ok = xTaskCreate(websocket_task_main,
                                "websocket_task",
                                task->config.task_stack_size,
                                task,
                                task->config.task_priority,
                                &task->task_handle);
    return ok == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}

void websocket_task_notify_connect(websocket_task_t *task)
{
    if (task != NULL && task->task_handle != NULL) {
        xTaskNotifyGive(task->task_handle);
    }
}

esp_err_t websocket_task_send_json(websocket_task_t *task, const char *json, size_t len, TickType_t ticks_to_wait)
{
    if (task == NULL || json == NULL || len == 0 || len > WEBSOCKET_TASK_JSON_MAX_LEN) {
        return ESP_ERR_INVALID_ARG;
    }

    websocket_tx_item_t item = {
        .type = WEBSOCKET_TX_JSON,
        .len = len,
    };
    memcpy(item.data, json, len);
    return xQueueSend(task->config.tx_queue, &item, ticks_to_wait) == pdTRUE ? ESP_OK : ESP_ERR_TIMEOUT;
}


esp_err_t websocket_task_close(websocket_task_t *task, TickType_t ticks_to_wait)
{
    if (task == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    websocket_tx_item_t item = {
        .type = WEBSOCKET_TX_CLOSE,
    };
    return xQueueSend(task->config.tx_queue, &item, ticks_to_wait) == pdTRUE ? ESP_OK : ESP_ERR_TIMEOUT;
}

esp_err_t websocket_task_set_rx_audio_enabled(websocket_task_t *task, bool enabled)
{
    if (task == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    task->rx_audio_enabled = enabled;
    ESP_LOGI(TAG, "WS_RX_AUDIO enabled=%d", enabled ? 1 : 0);
    return ESP_OK;
}

websocket_state_t websocket_task_get_state(const websocket_task_t *task)
{
    return task == NULL ? WS_STATE_DISCONNECTED : task->state;
}

esp_err_t websocket_task_get_last_error(const websocket_task_t *task)
{
    return task == NULL ? ESP_ERR_INVALID_ARG : task->last_error;
}

int64_t websocket_task_get_last_rx_frame_ms(const websocket_task_t *task)
{
    return task == NULL ? 0 : task->last_rx_frame_ms;
}

static void websocket_task_main(void *arg)
{
    websocket_task_t *task = arg;

    while (true) {
        switch (task->state) {
        case WS_STATE_DISCONNECTED:
            websocket_wait_and_connect(task);
            break;

        case WS_STATE_CONNECTED:
            websocket_tx_queue_get(task);
            websocket_audio_tx_ringbuf_get(task);
            websocket_recv_once(task);
            break;

        default:
            websocket_force_close(task);
            task->state = WS_STATE_DISCONNECTED;
            break;
        }
    }
}

static void websocket_wait_and_connect(websocket_task_t *task)
{
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);

    esp_err_t ret = websocket_connect(task);
    if (ret == ESP_OK) {
        task->last_error = ESP_OK;
        task->state = WS_STATE_CONNECTED;
        return;
    }

    websocket_post_error(task, ret);
    task->state = WS_STATE_DISCONNECTED;
}

static void websocket_tx_queue_get(websocket_task_t *task)
{
    websocket_tx_item_t item;

    while (xQueueReceive(task->config.tx_queue, &item, 0) == pdTRUE) {
        switch (item.type) {
        case WEBSOCKET_TX_JSON:
            if (websocket_send_text(task, item.data, item.len) != ESP_OK) {
                websocket_close_and_disconnect(task, ESP_FAIL);
                return;
            }
            break;

        case WEBSOCKET_TX_CLOSE:
            websocket_close_and_disconnect(task, ESP_OK);
            return;
        }
    }
}

static void websocket_audio_tx_ringbuf_get(websocket_task_t *task)
{
    if (task->state != WS_STATE_CONNECTED) {
        return;
    }

    for (uint32_t i = 0; i < task->config.audio_frames_per_loop; ++i) {
        int n = rb_read(task->config.audio_tx_ringbuf,
                        (char *)task->audio_tx_buf,
                        sizeof(task->audio_tx_buf),
                        0);
        if (n <= 0) {
            return;
        }
        int tx_filled = rb_bytes_filled(task->config.audio_tx_ringbuf);
        int tx_available = rb_bytes_available(task->config.audio_tx_ringbuf);
        if (websocket_send_binary(task, task->audio_tx_buf, (size_t)n) != ESP_OK) {
            websocket_close_and_disconnect(task, ESP_FAIL);
            return;
        }
        websocket_note_tx_binary(task, (size_t)n, tx_filled, tx_available);
    }
}

static void websocket_recv_once(websocket_task_t *task)
{
    if (task->state != WS_STATE_CONNECTED) {
        return;
    }

    websocket_frame_t frame = {0};
    esp_err_t ret = websocket_recv_frame(task, &frame);
    if (ret != ESP_OK) {
        websocket_close_and_disconnect(task, ret);
        return;
    }

    switch (frame.type) {
    case WEBSOCKET_FRAME_TEXT:
        websocket_note_rx_frame(task);
        websocket_post_rx_json(task, frame.data, frame.len);
        break;

    case WEBSOCKET_FRAME_BINARY:
        websocket_note_rx_frame(task);
        if (websocket_write_rx_audio(task, frame.data, frame.len) != ESP_OK) {
            websocket_close_and_disconnect(task, ESP_ERR_NO_MEM);
        }
        break;

    case WEBSOCKET_FRAME_BINARY_STREAMED:
        websocket_note_rx_frame(task);
        break;

    case WEBSOCKET_FRAME_TIMEOUT:
        websocket_maybe_post_rx_idle_timeout(task);
        break;

    case WEBSOCKET_FRAME_CLOSED:
        websocket_close_and_disconnect(task, ESP_OK);
        break;

    case WEBSOCKET_FRAME_ERROR:
        websocket_close_and_disconnect(task, frame.error);
        break;
    }
}

static esp_err_t websocket_connect(websocket_task_t *task)
{
    websocket_uri_t uri;
    esp_err_t ret = parse_uri(task->config.uri, &uri);
    if (ret != ESP_OK) {
        task->last_error = ret;
        return ret;
    }

    websocket_force_close(task);
    task->parent_transport = uri.secure ? esp_transport_ssl_init() : esp_transport_tcp_init();
    if (task->parent_transport == NULL) {
        task->last_error = ESP_ERR_NO_MEM;
        return ESP_ERR_NO_MEM;
    }

    task->ws_transport = esp_transport_ws_init(task->parent_transport);
    if (task->ws_transport == NULL) {
        websocket_force_close(task);
        task->last_error = ESP_ERR_NO_MEM;
        return ESP_ERR_NO_MEM;
    }

    esp_transport_ws_set_path(task->ws_transport, uri.path);
    int rc = esp_transport_connect(task->ws_transport, uri.host, uri.port, (int)task->config.connect_timeout_ms);
    if (rc < 0) {
        ret = ESP_FAIL;
        task->last_error = ret;
        websocket_force_close(task);
        return ret;
    }

    task->last_rx_frame_ms = websocket_now_ms();
    task->last_tx_audio_log_ms = 0;
    task->last_rx_audio_log_ms = 0;
    task->tx_audio_bytes = 0;
    task->tx_audio_frames = 0;
    task->tx_audio_last_log_bytes = 0;
    task->rx_audio_bytes = 0;
    task->rx_audio_frames = 0;
    task->rx_audio_last_log_bytes = 0;
    return ESP_OK;
}

static void websocket_close_and_disconnect(websocket_task_t *task, esp_err_t reason)
{
    task->last_error = reason;
    websocket_force_close(task);

    if (reason == ESP_OK) {
        websocket_post_closed(task);
    } else {
        websocket_post_error(task, reason);
    }

    task->state = WS_STATE_DISCONNECTED;
}

static void websocket_force_close(websocket_task_t *task)
{
    if (task->ws_transport != NULL) {
        (void)esp_transport_close(task->ws_transport);
        (void)esp_transport_destroy(task->ws_transport);
        task->ws_transport = NULL;
    }
    if (task->parent_transport != NULL) {
        (void)esp_transport_destroy(task->parent_transport);
        task->parent_transport = NULL;
    }
}

static esp_err_t websocket_send_text(websocket_task_t *task, const char *data, size_t len)
{
    if (task->ws_transport == NULL || len > INT_MAX) {
        return ESP_ERR_INVALID_STATE;
    }
    int written = esp_transport_ws_send_raw(task->ws_transport,
                                            WS_TRANSPORT_OPCODES_TEXT | WS_TRANSPORT_OPCODES_FIN,
                                            data,
                                            (int)len,
                                            (int)task->config.send_timeout_ms);
    return written == (int)len ? ESP_OK : ESP_FAIL;
}

static esp_err_t websocket_send_binary(websocket_task_t *task, const uint8_t *data, size_t len)
{
    if (task->ws_transport == NULL || len > INT_MAX) {
        return ESP_ERR_INVALID_STATE;
    }
    int written = esp_transport_write(task->ws_transport, (const char *)data, (int)len, (int)task->config.send_timeout_ms);
    return written == (int)len ? ESP_OK : ESP_FAIL;
}

static esp_err_t websocket_recv_frame(websocket_task_t *task, websocket_frame_t *frame)
{
    if (task->ws_transport == NULL || frame == NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    // recv timeout only means no frame is currently available; the connection stays open.
    int read_len = esp_transport_read(task->ws_transport,
                                      (char *)task->recv_buf,
                                      sizeof(task->recv_buf),
                                      (int)task->config.recv_timeout_ms);
    if (read_len == 0) {
        frame->type = WEBSOCKET_FRAME_TIMEOUT;
        return ESP_OK;
    }
    if (read_len < 0) {
        if (esp_transport_ws_poll_connection_closed(task->ws_transport, 0) == 1) {
            frame->type = WEBSOCKET_FRAME_CLOSED;
            return ESP_OK;
        }
        frame->type = WEBSOCKET_FRAME_ERROR;
        frame->error = ESP_FAIL;
        return ESP_OK;
    }

    // esp_transport_ws exposes opcode and full payload length after the first read.
    ws_transport_opcodes_t opcode = esp_transport_ws_get_read_opcode(task->ws_transport);
    int payload_len = esp_transport_ws_get_read_payload_len(task->ws_transport);
    if (payload_len < read_len) {
        frame->type = WEBSOCKET_FRAME_ERROR;
        frame->error = ESP_ERR_INVALID_SIZE;
        return ESP_OK;
    }
    if (opcode == WS_TRANSPORT_OPCODES_BINARY && payload_len > (int)sizeof(task->recv_buf)) {
        esp_err_t stream_ret = websocket_write_rx_audio(task, task->recv_buf, (size_t)read_len);
        if (stream_ret != ESP_OK) {
            frame->type = WEBSOCKET_FRAME_ERROR;
            frame->error = stream_ret;
            return ESP_OK;
        }

        int total = read_len;
        while (total < payload_len) {
            int to_read = payload_len - total;
            if (to_read > (int)sizeof(task->recv_buf)) {
                to_read = sizeof(task->recv_buf);
            }
            int n = esp_transport_read(task->ws_transport,
                                       (char *)task->recv_buf,
                                       to_read,
                                       (int)task->config.send_timeout_ms);
            if (n <= 0) {
                frame->type = WEBSOCKET_FRAME_ERROR;
                frame->error = n == 0 ? ESP_ERR_TIMEOUT : ESP_FAIL;
                return ESP_OK;
            }
            stream_ret = websocket_write_rx_audio(task, task->recv_buf, (size_t)n);
            if (stream_ret != ESP_OK) {
                frame->type = WEBSOCKET_FRAME_ERROR;
                frame->error = stream_ret;
                return ESP_OK;
            }
            total += n;
        }

        frame->type = WEBSOCKET_FRAME_BINARY_STREAMED;
        frame->len = (size_t)payload_len;
        return ESP_OK;
    }
    if (payload_len > (int)sizeof(task->recv_buf)) {
        frame->type = WEBSOCKET_FRAME_ERROR;
        frame->error = ESP_ERR_INVALID_SIZE;
        return ESP_OK;
    }

    // The first read may return only part of the payload, so finish reading this frame.
    int total = read_len;
    while (total < payload_len) {
        int n = esp_transport_read(task->ws_transport,
                                   (char *)task->recv_buf + total,
                                   payload_len - total,
                                   (int)task->config.send_timeout_ms);
        if (n <= 0) {
            frame->type = WEBSOCKET_FRAME_ERROR;
            frame->error = n == 0 ? ESP_ERR_TIMEOUT : ESP_FAIL;
            return ESP_OK;
        }
        total += n;
    }

    // Frame ownership stays inside task->recv_buf; callers must consume before next recv.
    frame->data = task->recv_buf;
    frame->len = (size_t)payload_len;
    if (opcode == WS_TRANSPORT_OPCODES_TEXT) {
        frame->type = WEBSOCKET_FRAME_TEXT;
    } else if (opcode == WS_TRANSPORT_OPCODES_BINARY) {
        frame->type = WEBSOCKET_FRAME_BINARY;
    } else if (opcode == WS_TRANSPORT_OPCODES_CLOSE) {
        frame->type = WEBSOCKET_FRAME_CLOSED;
    } else {
        frame->type = WEBSOCKET_FRAME_ERROR;
        frame->error = ESP_ERR_INVALID_RESPONSE;
    }
    return ESP_OK;
}

static esp_err_t websocket_write_rx_audio(websocket_task_t *task, const uint8_t *data, size_t len)
{
    if (task == NULL || data == NULL || len > INT_MAX) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!task->rx_audio_enabled) {
        int64_t now_ms = websocket_now_ms();
        if (task->last_rx_audio_log_ms == 0 ||
            now_ms - task->last_rx_audio_log_ms >= WS_RX_AUDIO_LOG_INTERVAL_MS) {
            ESP_LOGI(TAG, "WS_RX_AUDIO dropped len=%u rx_enabled=0", (unsigned)len);
            task->last_rx_audio_log_ms = now_ms;
        }
        return ESP_OK;
    }
    int rx_filled_before = rb_bytes_filled(task->config.audio_rx_ringbuf);
    int rx_available_before = rb_bytes_available(task->config.audio_rx_ringbuf);
    int64_t start_ms = websocket_now_ms();
    int written = rb_write(task->config.audio_rx_ringbuf,
                           (char *)data,
                           (int)len,
                           pdMS_TO_TICKS(WS_RX_AUDIO_WRITE_TIMEOUT_MS));
    int64_t waited_ms = websocket_now_ms() - start_ms;
    int rx_filled_after = rb_bytes_filled(task->config.audio_rx_ringbuf);
    int rx_available_after = rb_bytes_available(task->config.audio_rx_ringbuf);
    if (written != (int)len) {
        ESP_LOGW(TAG,
                 "WS_RX_AUDIO write_failed len=%u written=%d waited_ms=%lld rx_filled=%d rx_avail=%d",
                 (unsigned)len,
                 written,
                 (long long)waited_ms,
                 rx_filled_after,
                 rx_available_after);
        return ESP_ERR_NO_MEM;
    }

    task->rx_audio_bytes += (uint32_t)written;
    task->rx_audio_frames++;
    uint32_t delta_bytes = task->rx_audio_bytes - task->rx_audio_last_log_bytes;
    int64_t now_ms = websocket_now_ms();
    if (task->last_rx_audio_log_ms == 0 ||
        now_ms - task->last_rx_audio_log_ms >= WS_RX_AUDIO_LOG_INTERVAL_MS ||
        delta_bytes >= WS_RX_AUDIO_LOG_BYTES ||
        waited_ms > 20) {
        ESP_LOGI(TAG,
                 "WS_RX_AUDIO total_bytes=%u delta_bytes=%u frames=%u len=%u waited_ms=%lld rx_before=%d/%d rx_after=%d/%d",
                 (unsigned)task->rx_audio_bytes,
                 (unsigned)delta_bytes,
                 (unsigned)task->rx_audio_frames,
                 (unsigned)len,
                 (long long)waited_ms,
                 rx_filled_before,
                 rx_available_before,
                 rx_filled_after,
                 rx_available_after);
        task->last_rx_audio_log_ms = now_ms;
        task->rx_audio_last_log_bytes = task->rx_audio_bytes;
    }
    return ESP_OK;
}

static void websocket_post_rx_json(websocket_task_t *task, const uint8_t *data, size_t len)
{
    if (len > WEBSOCKET_TASK_JSON_MAX_LEN) {
        websocket_close_and_disconnect(task, ESP_ERR_INVALID_SIZE);
        return;
    }

    websocket_rx_item_t item = {
        .type = WEBSOCKET_RX_JSON,
        .len = len,
    };
    memcpy(item.data, data, len);
    if (xQueueSend(task->config.rx_queue, &item, 0) != pdTRUE) {
        websocket_close_and_disconnect(task, ESP_ERR_TIMEOUT);
    }
}

static void websocket_post_closed(websocket_task_t *task)
{
    websocket_rx_item_t item = {
        .type = WEBSOCKET_RX_CLOSED,
    };
    (void)xQueueSend(task->config.rx_queue, &item, 0);
}

static void websocket_post_error(websocket_task_t *task, esp_err_t error)
{
    websocket_rx_item_t item = {
        .type = WEBSOCKET_RX_ERROR,
        .error = error,
    };
    (void)xQueueSend(task->config.rx_queue, &item, 0);
}

static void websocket_post_rx_idle_timeout(websocket_task_t *task)
{
    websocket_rx_item_t item = {
        .type = WEBSOCKET_RX_IDLE_TIMEOUT,
        .error = ESP_ERR_TIMEOUT,
    };
    (void)xQueueSend(task->config.rx_queue, &item, 0);
}

static int64_t websocket_now_ms(void)
{
    return esp_timer_get_time() / 1000;
}

static void websocket_note_tx_binary(websocket_task_t *task, size_t len, int tx_filled, int tx_available)
{
    int64_t now_ms = websocket_now_ms();
    task->tx_audio_bytes += (uint32_t)len;
    task->tx_audio_frames++;

    uint32_t delta_bytes = task->tx_audio_bytes - task->tx_audio_last_log_bytes;
    if (task->last_tx_audio_log_ms == 0 ||
        now_ms - task->last_tx_audio_log_ms >= WS_TX_AUDIO_LOG_INTERVAL_MS ||
        delta_bytes >= WS_TX_AUDIO_LOG_BYTES) {
        ESP_LOGI(TAG,
                 "WS_TX_AUDIO total_bytes=%u delta_bytes=%u frames=%u tx_filled=%d tx_avail=%d rx_filled=%d rx_avail=%d",
                 (unsigned)task->tx_audio_bytes,
                 (unsigned)delta_bytes,
                 (unsigned)task->tx_audio_frames,
                 tx_filled,
                 tx_available,
                 rb_bytes_filled(task->config.audio_rx_ringbuf),
                 rb_bytes_available(task->config.audio_rx_ringbuf));
        task->last_tx_audio_log_ms = now_ms;
        task->tx_audio_last_log_bytes = task->tx_audio_bytes;
    }
}

static void websocket_note_rx_frame(websocket_task_t *task)
{
    task->last_rx_frame_ms = websocket_now_ms();
}

static void websocket_maybe_post_rx_idle_timeout(websocket_task_t *task)
{
    if (task->config.rx_idle_timeout_ms == 0 || task->last_rx_frame_ms <= 0) {
        return;
    }

    int64_t elapsed_ms = websocket_now_ms() - task->last_rx_frame_ms;
    if (elapsed_ms >= (int64_t)task->config.rx_idle_timeout_ms) {
        websocket_post_rx_idle_timeout(task);
        task->last_rx_frame_ms = websocket_now_ms();
    }
}

static esp_err_t parse_uri(const char *uri, websocket_uri_t *out)
{
    if (uri == NULL || out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    memset(out, 0, sizeof(*out));
    const char *cursor = NULL;
    if (strncmp(uri, "ws://", 5) == 0) {
        out->secure = false;
        out->port = 80;
        cursor = uri + 5;
    } else if (strncmp(uri, "wss://", 6) == 0) {
        out->secure = true;
        out->port = 443;
        cursor = uri + 6;
    } else {
        return ESP_ERR_INVALID_ARG;
    }

    const char *path = strchr(cursor, '/');
    size_t host_port_len = path == NULL ? strlen(cursor) : (size_t)(path - cursor);
    if (host_port_len == 0 || host_port_len >= WS_URI_MAX_HOST_LEN) {
        return ESP_ERR_INVALID_ARG;
    }

    const char *colon = memchr(cursor, ':', host_port_len);
    size_t host_len = colon == NULL ? host_port_len : (size_t)(colon - cursor);
    if (host_len == 0 || host_len >= sizeof(out->host)) {
        return ESP_ERR_INVALID_ARG;
    }
    memcpy(out->host, cursor, host_len);
    out->host[host_len] = '\0';

    if (colon != NULL) {
        char port_buf[8] = {0};
        size_t port_len = host_port_len - host_len - 1;
        if (port_len == 0 || port_len >= sizeof(port_buf)) {
            return ESP_ERR_INVALID_ARG;
        }
        memcpy(port_buf, colon + 1, port_len);
        out->port = atoi(port_buf);
        if (out->port <= 0 || out->port > 65535) {
            return ESP_ERR_INVALID_ARG;
        }
    }

    if (path == NULL || *path == '\0') {
        strcpy(out->path, "/");
        return ESP_OK;
    }
    if (strlen(path) >= sizeof(out->path)) {
        return ESP_ERR_INVALID_ARG;
    }
    strcpy(out->path, path);
    return ESP_OK;
}
