#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "ringbuf.h"

#ifdef __cplusplus
extern "C" {
#endif

#define WEBSOCKET_TASK_JSON_MAX_LEN              1024U
#define WEBSOCKET_TASK_RECV_BUFFER_SIZE          4096U
#define WEBSOCKET_TASK_AUDIO_BUFFER_SIZE         1024U
#define WEBSOCKET_TASK_CONNECT_TIMEOUT_MS        5000U
#define WEBSOCKET_TASK_SEND_TIMEOUT_MS           5000U
#define WEBSOCKET_TASK_RECV_TIMEOUT_MS           20U
#define WEBSOCKET_TASK_AUDIO_FRAMES_PER_LOOP     4U
#define WEBSOCKET_TASK_RX_IDLE_TIMEOUT_MS        60000U
#define WEBSOCKET_TASK_DEFAULT_STACK_SIZE        6144U
#define WEBSOCKET_TASK_DEFAULT_PRIORITY          5U

typedef struct websocket_task websocket_task_t;

typedef enum {
    WS_STATE_DISCONNECTED = 0,
    WS_STATE_CONNECTED,
} websocket_state_t;

typedef enum {
    WEBSOCKET_TX_JSON = 0,
    WEBSOCKET_TX_CLOSE,
} websocket_tx_type_t;

typedef struct {
    websocket_tx_type_t type;
    size_t len;
    char data[WEBSOCKET_TASK_JSON_MAX_LEN];
} websocket_tx_item_t;

typedef enum {
    WEBSOCKET_RX_JSON = 0,
    WEBSOCKET_RX_CLOSED,
    WEBSOCKET_RX_ERROR,
    WEBSOCKET_RX_IDLE_TIMEOUT,
} websocket_rx_type_t;

typedef struct {
    websocket_rx_type_t type;
    esp_err_t error;
    size_t len;
    char data[WEBSOCKET_TASK_JSON_MAX_LEN];
} websocket_rx_item_t;

typedef struct {
    const char *uri;
    QueueHandle_t tx_queue;
    QueueHandle_t rx_queue;
    ringbuf_handle_t audio_tx_ringbuf;
    ringbuf_handle_t audio_rx_ringbuf;
    uint32_t connect_timeout_ms;
    uint32_t send_timeout_ms;
    uint32_t recv_timeout_ms;
    uint32_t rx_idle_timeout_ms;
    uint32_t audio_frames_per_loop;
    uint32_t task_stack_size;
    UBaseType_t task_priority;
} websocket_task_config_t;

esp_err_t websocket_task_create(websocket_task_t **out_task, const websocket_task_config_t *config);
void websocket_task_destroy(websocket_task_t *task);

esp_err_t websocket_task_start(websocket_task_t *task);
void websocket_task_notify_connect(websocket_task_t *task);
esp_err_t websocket_task_send_json(websocket_task_t *task, const char *json, size_t len, TickType_t ticks_to_wait);
esp_err_t websocket_task_close(websocket_task_t *task, TickType_t ticks_to_wait);
esp_err_t websocket_task_set_rx_audio_enabled(websocket_task_t *task, bool enabled);

websocket_state_t websocket_task_get_state(const websocket_task_t *task);
esp_err_t websocket_task_get_last_error(const websocket_task_t *task);
int64_t websocket_task_get_last_rx_frame_ms(const websocket_task_t *task);

#ifdef __cplusplus
}
#endif
