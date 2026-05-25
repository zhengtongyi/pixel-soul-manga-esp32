#include "cloud_transport.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "esp_transport.h"
#include "esp_transport_tcp.h"
#include "esp_transport_ws.h"

#define CLOUD_TRANSPORT_HOST_MAX_LEN 128
#define CLOUD_TRANSPORT_PATH_MAX_LEN 128
#define CLOUD_TRANSPORT_DEFAULT_PORT 80
#define CLOUD_TRANSPORT_SEND_CHUNK_SIZE 4096U
#define CLOUD_TRANSPORT_PAYLOAD_READ_TIMEOUT_MS 5000U

typedef struct {
    char host[CLOUD_TRANSPORT_HOST_MAX_LEN];
    char path[CLOUD_TRANSPORT_PATH_MAX_LEN];
    int port;
} cloud_transport_uri_t;

typedef struct {
    int read_ret;
    size_t payload_len;
    cloud_transport_frame_type_t type;
} cloud_transport_read_head_t;

struct cloud_transport {
    esp_transport_handle_t tcp;
    esp_transport_handle_t ws;
    cloud_transport_state_t state;
    esp_err_t last_error;
};

static const char *TAG = "cloud_transport";

static void cloud_transport_cleanup_handles(cloud_transport_t *transport)
{
    if (transport == NULL) {
        return;
    }

    if (transport->ws != NULL) {
        (void)esp_transport_close(transport->ws);
        (void)esp_transport_destroy(transport->ws);
        transport->ws = NULL;
    }

    if (transport->tcp != NULL) {
        (void)esp_transport_close(transport->tcp);
        (void)esp_transport_destroy(transport->tcp);
        transport->tcp = NULL;
    }
}

static void cloud_transport_enter_error(cloud_transport_t *transport, esp_err_t err)
{
    if (transport == NULL) {
        return;
    }

    cloud_transport_cleanup_handles(transport);
    transport->state = CLOUD_TRANSPORT_STATE_ERROR;
    transport->last_error = err;
}

static void cloud_transport_enter_closed(cloud_transport_t *transport, esp_err_t err)
{
    if (transport == NULL) {
        return;
    }

    cloud_transport_cleanup_handles(transport);
    transport->state = CLOUD_TRANSPORT_STATE_CLOSED;
    transport->last_error = err;
}

static esp_err_t copy_slice(char *dst, size_t dst_size, const char *start, size_t len)
{
    if (dst == NULL || dst_size == 0 || start == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (len == 0 || len >= dst_size) {
        return ESP_ERR_INVALID_SIZE;
    }

    memcpy(dst, start, len);
    dst[len] = '\0';
    return ESP_OK;
}

static bool parse_port(const char *start, size_t len, int *out_port)
{
    int port = 0;

    if (start == NULL || len == 0 || out_port == NULL) {
        return false;
    }

    for (size_t i = 0; i < len; i++) {
        char ch = start[i];

        if (ch < '0' || ch > '9') {
            return false;
        }

        port = port * 10 + (ch - '0');
        if (port > 65535) {
            return false;
        }
    }

    if (port <= 0) {
        return false;
    }

    *out_port = port;
    return true;
}

static esp_err_t parse_ws_uri(const char *uri, cloud_transport_uri_t *parts)
{
    const char *host = NULL;
    const char *path = NULL;
    const char *port_ptr = NULL;
    size_t host_len = 0;
    esp_err_t err;

    if (uri == NULL || parts == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (strncmp(uri, "wss://", 6) == 0) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    if (strncmp(uri, "ws://", 5) != 0) {
        return ESP_ERR_INVALID_ARG;
    }

    memset(parts, 0, sizeof(*parts));
    parts->port = CLOUD_TRANSPORT_DEFAULT_PORT;

    host = uri + 5;
    path = strchr(host, '/');
    port_ptr = strchr(host, ':');
    if (port_ptr != NULL && path != NULL && port_ptr > path) {
        port_ptr = NULL;
    }

    if (port_ptr != NULL) {
        size_t port_len;

        host_len = (size_t)(port_ptr - host);
        if (path != NULL) {
            port_len = (size_t)(path - port_ptr - 1);
        } else {
            port_len = strlen(port_ptr + 1);
        }
        if (!parse_port(port_ptr + 1, port_len, &parts->port)) {
            return ESP_ERR_INVALID_ARG;
        }
    } else if (path != NULL) {
        host_len = (size_t)(path - host);
    } else {
        host_len = strlen(host);
    }

    err = copy_slice(parts->host, sizeof(parts->host), host, host_len);
    if (err != ESP_OK) {
        return err;
    }

    if (path == NULL) {
        (void)copy_slice(parts->path, sizeof(parts->path), "/", 1);
        return ESP_OK;
    }

    return copy_slice(parts->path, sizeof(parts->path), path, strlen(path));
}

static bool transport_ready(const cloud_transport_t *transport)
{
    return transport != NULL &&
           transport->ws != NULL &&
           transport->state == CLOUD_TRANSPORT_STATE_CONNECTED;
}

static esp_err_t map_read_error(cloud_transport_t *transport, int read_ret)
{
    if (read_ret == ERR_TCP_TRANSPORT_CONNECTION_TIMEOUT) {
        return ESP_ERR_TIMEOUT;
    }

    if (read_ret == ERR_TCP_TRANSPORT_CONNECTION_CLOSED_BY_FIN ||
        esp_transport_ws_poll_connection_closed(transport->ws, 0) == 1) {
        cloud_transport_enter_closed(transport, ESP_ERR_INVALID_STATE);
        return ESP_ERR_INVALID_STATE;
    }

    cloud_transport_enter_error(transport, ESP_FAIL);
    return ESP_FAIL;
}

static cloud_transport_frame_type_t type_from_opcode(ws_transport_opcodes_t opcode)
{
    switch (opcode) {
    case WS_TRANSPORT_OPCODES_TEXT:
        return CLOUD_TRANSPORT_FRAME_TEXT;
    case WS_TRANSPORT_OPCODES_BINARY:
        return CLOUD_TRANSPORT_FRAME_BINARY;
    case WS_TRANSPORT_OPCODES_CLOSE:
        return CLOUD_TRANSPORT_FRAME_CLOSE;
    default:
        return CLOUD_TRANSPORT_FRAME_NONE;
    }
}

static uint32_t remaining_timeout_ms(int64_t deadline_ms)
{
    int64_t now_ms = esp_timer_get_time() / 1000;

    if (now_ms >= deadline_ms) {
        return 0;
    }

    return (uint32_t)(deadline_ms - now_ms);
}

static esp_err_t validate_recv_args(cloud_transport_t *transport,
                                    const cloud_transport_frame_t *frame,
                                    const void *buffer,
                                    size_t buffer_size)
{
    if (frame == NULL || buffer == NULL || buffer_size == 0 || buffer_size > (size_t)INT_MAX) {
        if (transport != NULL) {
            transport->last_error = ESP_ERR_INVALID_ARG;
        }
        return ESP_ERR_INVALID_ARG;
    }
    if (!transport_ready(transport)) {
        if (transport != NULL) {
            transport->last_error = ESP_ERR_INVALID_STATE;
        }
        return ESP_ERR_INVALID_STATE;
    }

    return ESP_OK;
}

static esp_err_t read_frame_head(cloud_transport_t *transport,
                                 void *buffer,
                                 size_t buffer_size,
                                 uint32_t timeout_ms,
                                 cloud_transport_read_head_t *head)
{
    int payload_len;
    ws_transport_opcodes_t opcode;

    memset(head, 0, sizeof(*head));
    head->read_ret = esp_transport_read(transport->ws, (char *)buffer, (int)buffer_size, (int)timeout_ms);
    opcode = esp_transport_ws_get_read_opcode(transport->ws);
    payload_len = esp_transport_ws_get_read_payload_len(transport->ws);

    head->type = type_from_opcode(opcode);
    head->payload_len = payload_len > 0 ? (size_t)payload_len : 0U;
    return ESP_OK;
}

static void fill_frame_metadata(cloud_transport_frame_t *frame, const cloud_transport_read_head_t *head)
{
    frame->type = head->type;
    frame->payload_len = head->payload_len;
    frame->bytes_read = head->read_ret > 0 ? (size_t)head->read_ret : 0U;
    if (frame->payload_len < frame->bytes_read) {
        frame->payload_len = frame->bytes_read;
    }
}

static esp_err_t handle_recv_control_frame(cloud_transport_t *transport,
                                           const cloud_transport_read_head_t *head,
                                           const cloud_transport_frame_t *frame,
                                           bool *handled)
{
    *handled = true;

    if (head->type == CLOUD_TRANSPORT_FRAME_NONE) {
        if (head->read_ret == 0) {
            return ESP_ERR_TIMEOUT;
        }
        cloud_transport_enter_error(transport, ESP_ERR_NOT_SUPPORTED);
        return ESP_ERR_NOT_SUPPORTED;
    }

    if (frame->type == CLOUD_TRANSPORT_FRAME_CLOSE) {
        cloud_transport_enter_closed(transport, ESP_OK);
        return ESP_OK;
    }

    if (head->read_ret == 0 && frame->payload_len == 0) {
        return ESP_OK;
    }
    if (head->read_ret == 0) {
        return ESP_ERR_TIMEOUT;
    }

    *handled = false;
    return ESP_OK;
}

static esp_err_t read_remaining_payload(cloud_transport_t *transport,
                                        uint8_t *buffer,
                                        size_t first_read,
                                        int64_t deadline_ms,
                                        cloud_transport_frame_t *frame)
{
    size_t total = first_read;

    while (total < frame->payload_len) {
        uint8_t *target = buffer + total;
        size_t remaining = frame->payload_len - total;
        uint32_t timeout_ms = remaining_timeout_ms(deadline_ms);
        int read_ret;

        read_ret = esp_transport_read(transport->ws, (char *)target, (int)remaining, (int)timeout_ms);
        if (read_ret <= 0) {
            if (read_ret == ERR_TCP_TRANSPORT_CONNECTION_TIMEOUT) {
                cloud_transport_enter_error(transport, ESP_ERR_TIMEOUT);
                return ESP_ERR_TIMEOUT;
            }
            return map_read_error(transport, read_ret);
        }

        total += (size_t)read_ret;
    }

    frame->bytes_read = frame->payload_len;
    return ESP_OK;
}

esp_err_t cloud_transport_create(cloud_transport_t **out_transport)
{
    cloud_transport_t *transport;

    if (out_transport == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    *out_transport = NULL;
    transport = calloc(1, sizeof(*transport));
    if (transport == NULL) {
        return ESP_ERR_NO_MEM;
    }

    transport->state = CLOUD_TRANSPORT_STATE_IDLE;
    transport->last_error = ESP_OK;

    *out_transport = transport;
    return ESP_OK;
}

void cloud_transport_destroy(cloud_transport_t *transport)
{
    if (transport == NULL) {
        return;
    }

    cloud_transport_cleanup_handles(transport);
    free(transport);
}

esp_err_t cloud_transport_connect(cloud_transport_t *transport, const cloud_transport_config_t *config)
{
    cloud_transport_uri_t uri;
    esp_err_t err;
    int ret;

    if (transport == NULL || config == NULL || config->connect_timeout_ms == 0) {
        if (transport != NULL) {
            transport->last_error = ESP_ERR_INVALID_ARG;
        }
        return ESP_ERR_INVALID_ARG;
    }
    if (transport->state == CLOUD_TRANSPORT_STATE_CONNECTED ||
        transport->state == CLOUD_TRANSPORT_STATE_CONNECTING) {
        transport->last_error = ESP_ERR_INVALID_STATE;
        return ESP_ERR_INVALID_STATE;
    }

    err = parse_ws_uri(config->uri, &uri);
    if (err != ESP_OK) {
        cloud_transport_enter_error(transport, err);
        return err;
    }

    cloud_transport_cleanup_handles(transport);
    transport->state = CLOUD_TRANSPORT_STATE_CONNECTING;
    transport->last_error = ESP_OK;

    transport->tcp = esp_transport_tcp_init();
    if (transport->tcp == NULL) {
        cloud_transport_enter_error(transport, ESP_ERR_NO_MEM);
        return ESP_ERR_NO_MEM;
    }

    transport->ws = esp_transport_ws_init(transport->tcp);
    if (transport->ws == NULL) {
        cloud_transport_enter_error(transport, ESP_ERR_NO_MEM);
        return ESP_ERR_NO_MEM;
    }

    esp_transport_ws_set_path(transport->ws, uri.path);

    ESP_LOGI(TAG, "connect start host=%s port=%d path=%s", uri.host, uri.port, uri.path);
    ret = esp_transport_connect(transport->ws, uri.host, uri.port, (int)config->connect_timeout_ms);
    if (ret < 0) {
        ESP_LOGE(TAG, "websocket connect failed host=%s port=%d", uri.host, uri.port);
        cloud_transport_enter_error(transport, ESP_FAIL);
        return ESP_FAIL;
    }

    transport->state = CLOUD_TRANSPORT_STATE_CONNECTED;
    transport->last_error = ESP_OK;
    ESP_LOGI(TAG, "websocket connected");
    return ESP_OK;
}

esp_err_t cloud_transport_close(cloud_transport_t *transport)
{
    if (transport == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    if (transport->state == CLOUD_TRANSPORT_STATE_ERROR) {
        cloud_transport_cleanup_handles(transport);
        transport->state = CLOUD_TRANSPORT_STATE_CLOSED;
        return ESP_OK;
    }

    cloud_transport_enter_closed(transport, ESP_OK);
    return ESP_OK;
}

bool cloud_transport_is_connected(const cloud_transport_t *transport)
{
    return transport_ready(transport);
}

cloud_transport_state_t cloud_transport_get_state(const cloud_transport_t *transport)
{
    if (transport == NULL) {
        return CLOUD_TRANSPORT_STATE_ERROR;
    }

    return transport->state;
}

esp_err_t cloud_transport_get_last_error(const cloud_transport_t *transport)
{
    if (transport == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    return transport->last_error;
}

esp_err_t cloud_transport_send_text(cloud_transport_t *transport,
                                    const char *text,
                                    size_t len,
                                    uint32_t timeout_ms)
{
    int ret;

    if (text == NULL || len == 0 || len > (size_t)INT_MAX) {
        if (transport != NULL) {
            transport->last_error = ESP_ERR_INVALID_ARG;
        }
        return ESP_ERR_INVALID_ARG;
    }
    if (!transport_ready(transport)) {
        if (transport != NULL) {
            transport->last_error = ESP_ERR_INVALID_STATE;
        }
        return ESP_ERR_INVALID_STATE;
    }

    ret = esp_transport_ws_send_raw(transport->ws,
                                    (ws_transport_opcodes_t)(WS_TRANSPORT_OPCODES_TEXT |
                                                             WS_TRANSPORT_OPCODES_FIN),
                                    text,
                                    (int)len,
                                    (int)timeout_ms);
    if (ret < 0 || (size_t)ret != len) {
        cloud_transport_enter_error(transport, ESP_FAIL);
        return ESP_FAIL;
    }

    return ESP_OK;
}

esp_err_t cloud_transport_send_binary(cloud_transport_t *transport,
                                      const void *data,
                                      size_t len,
                                      uint32_t timeout_ms)
{
    const uint8_t *source = (const uint8_t *)data;
    uint8_t *chunk = NULL;
    int64_t deadline_ms;
    size_t sent = 0;

    if (data == NULL || len == 0 || len > (size_t)INT_MAX) {
        if (transport != NULL) {
            transport->last_error = ESP_ERR_INVALID_ARG;
        }
        return ESP_ERR_INVALID_ARG;
    }
    if (!transport_ready(transport)) {
        if (transport != NULL) {
            transport->last_error = ESP_ERR_INVALID_STATE;
        }
        return ESP_ERR_INVALID_STATE;
    }

    /*
     * ESP-IDF WebSocket client 会原地 mask 上行 payload，然后再恢复原内容。
     * 设备 smoke 音频可能来自 flash const 数组，因此这里统一复制到可写分块缓冲再发送。
     */
    chunk = malloc(CLOUD_TRANSPORT_SEND_CHUNK_SIZE);
    if (chunk == NULL) {
        transport->last_error = ESP_ERR_NO_MEM;
        return ESP_ERR_NO_MEM;
    }

    deadline_ms = esp_timer_get_time() / 1000 + timeout_ms;
    while (sent < len) {
        size_t chunk_len = len - sent;
        ws_transport_opcodes_t opcode;
        uint32_t remaining_ms;
        int ret;

        if (chunk_len > CLOUD_TRANSPORT_SEND_CHUNK_SIZE) {
            chunk_len = CLOUD_TRANSPORT_SEND_CHUNK_SIZE;
        }
        memcpy(chunk, source + sent, chunk_len);

        if (sent == 0) {
            opcode = WS_TRANSPORT_OPCODES_BINARY;
        } else {
            opcode = WS_TRANSPORT_OPCODES_CONT;
        }
        if (sent + chunk_len == len) {
            opcode = (ws_transport_opcodes_t)(opcode | WS_TRANSPORT_OPCODES_FIN);
        }

        remaining_ms = remaining_timeout_ms(deadline_ms);
        if (remaining_ms == 0) {
            free(chunk);
            cloud_transport_enter_error(transport, ESP_ERR_TIMEOUT);
            return ESP_ERR_TIMEOUT;
        }

        ret = esp_transport_ws_send_raw(transport->ws,
                                        opcode,
                                        (const char *)chunk,
                                        (int)chunk_len,
                                        (int)remaining_ms);
        if (ret < 0 || (size_t)ret != chunk_len) {
            free(chunk);
            cloud_transport_enter_error(transport, ESP_FAIL);
            return ESP_FAIL;
        }

        sent += chunk_len;
    }

    free(chunk);
    return ESP_OK;
}

esp_err_t cloud_transport_recv(cloud_transport_t *transport,
                               cloud_transport_frame_t *frame,
                               void *buffer,
                               size_t buffer_size,
                               uint32_t timeout_ms)
{
    cloud_transport_read_head_t head;
    bool handled = false;
    esp_err_t ret;

    ret = validate_recv_args(transport, frame, buffer, buffer_size);
    if (ret != ESP_OK) {
        return ret;
    }

    memset(frame, 0, sizeof(*frame));

    ret = read_frame_head(transport, buffer, buffer_size, timeout_ms, &head);
    if (ret != ESP_OK) {
        return ret;
    }
    if (head.read_ret < 0) {
        return map_read_error(transport, head.read_ret);
    }

    fill_frame_metadata(frame, &head);

    ret = handle_recv_control_frame(transport, &head, frame, &handled);
    if (handled) {
        return ret;
    }

    if (frame->payload_len > buffer_size) {
        cloud_transport_enter_error(transport, ESP_ERR_INVALID_SIZE);
        return ESP_ERR_INVALID_SIZE;
    }

    return read_remaining_payload(transport,
                                  (uint8_t *)buffer,
                                  (size_t)head.read_ret,
                                  esp_timer_get_time() / 1000 + CLOUD_TRANSPORT_PAYLOAD_READ_TIMEOUT_MS,
                                  frame);
}
