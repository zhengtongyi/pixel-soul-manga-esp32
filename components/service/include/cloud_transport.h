#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct cloud_transport cloud_transport_t;

typedef enum {
    CLOUD_TRANSPORT_STATE_IDLE = 0,
    CLOUD_TRANSPORT_STATE_CONNECTING,
    CLOUD_TRANSPORT_STATE_CONNECTED,
    CLOUD_TRANSPORT_STATE_CLOSED,
    CLOUD_TRANSPORT_STATE_ERROR,
} cloud_transport_state_t;

typedef enum {
    CLOUD_TRANSPORT_FRAME_NONE = 0,
    CLOUD_TRANSPORT_FRAME_TEXT,
    CLOUD_TRANSPORT_FRAME_BINARY,
    CLOUD_TRANSPORT_FRAME_CLOSE,
} cloud_transport_frame_type_t;

typedef struct {
    cloud_transport_frame_type_t type;
    size_t payload_len;
    size_t bytes_read;
} cloud_transport_frame_t;

typedef struct {
    const char *uri;
    uint32_t connect_timeout_ms;
} cloud_transport_config_t;

/*
 * cloud_transport 只负责 WebSocket 帧收发。
 * 调用方必须串行调用本模块，并在上层处理协议顺序、重连和音频 buffer 生命周期。
 */
esp_err_t cloud_transport_create(cloud_transport_t **out_transport);
void cloud_transport_destroy(cloud_transport_t *transport);

esp_err_t cloud_transport_connect(cloud_transport_t *transport, const cloud_transport_config_t *config);
esp_err_t cloud_transport_close(cloud_transport_t *transport);
bool cloud_transport_is_connected(const cloud_transport_t *transport);
cloud_transport_state_t cloud_transport_get_state(const cloud_transport_t *transport);
esp_err_t cloud_transport_get_last_error(const cloud_transport_t *transport);

esp_err_t cloud_transport_send_text(cloud_transport_t *transport,
                                    const char *text,
                                    size_t len,
                                    uint32_t timeout_ms);
/*
 * 发送 binary WebSocket message。
 * data 可以来自只读 flash；实现内部会复制到可写分块缓冲，因为 ESP-IDF WS 客户端会原地 mask payload。
 */
esp_err_t cloud_transport_send_binary(cloud_transport_t *transport,
                                      const void *data,
                                      size_t len,
                                      uint32_t timeout_ms);

/*
 * 接收一整个 WebSocket payload。
 * timeout_ms 只限制等待下一帧起始的时间；一旦当前 frame 已开始，payload 补读使用 transport 内部超时策略。
 * 返回语义：
 * - ESP_OK：frame 已填充；close frame 会进入 CLOSED 状态。
 * - ESP_ERR_TIMEOUT：本次等待没有完整可用帧，连接仍保持 CONNECTED。
 * - ESP_ERR_INVALID_STATE：未连接、已关闭，或底层报告对端关闭。
 * - ESP_ERR_INVALID_SIZE：payload 超过 buffer_size，连接进入 ERROR 状态。
 * - ESP_FAIL：底层 transport I/O 错误，连接进入 ERROR 状态。
 */
esp_err_t cloud_transport_recv(cloud_transport_t *transport,
                               cloud_transport_frame_t *frame,
                               void *buffer,
                               size_t buffer_size,
                               uint32_t timeout_ms);

#ifdef __cplusplus
}
#endif
