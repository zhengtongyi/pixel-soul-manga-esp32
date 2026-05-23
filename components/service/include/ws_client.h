#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "cloud_protocol.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define WS_CLIENT_URI_MAX_LEN                 160
#define WS_CLIENT_DEFAULT_CONNECT_TIMEOUT_MS  5000U
#define WS_CLIENT_DEFAULT_IO_TIMEOUT_MS       5000U
#define WS_CLIENT_DEFAULT_SEND_JSON_BUFFER_SIZE 1024U
#define WS_CLIENT_DEFAULT_RECV_JSON_BUFFER_SIZE 1024U
#define WS_CLIENT_DEFAULT_PCM_BUFFER_SIZE     (1024U * 1024U)

typedef struct ws_client ws_client_t;

typedef enum {
    WS_CLIENT_STATE_IDLE = 0,
    WS_CLIENT_STATE_CONNECTING,
    WS_CLIENT_STATE_CONNECTED,
    WS_CLIENT_STATE_CLOSED,
    WS_CLIENT_STATE_ERROR,
} ws_client_state_t;

typedef enum {
    WS_CLIENT_RESULT_NONE = 0,
    WS_CLIENT_RESULT_CONNECT_ACK,
    WS_CLIENT_RESULT_HELLO_ACK,
    WS_CLIENT_RESULT_EVENT,
    WS_CLIENT_RESULT_AUDIO_CHUNK,
    WS_CLIENT_RESULT_STREAM_DATA,
    WS_CLIENT_RESULT_CLOUD_ERROR,
    WS_CLIENT_RESULT_DISCONNECT,
    WS_CLIENT_RESULT_TRANSPORT_CLOSED,
    WS_CLIENT_RESULT_TRANSPORT_ERROR,
    WS_CLIENT_RESULT_TIMEOUT,
    WS_CLIENT_RESULT_PROTOCOL_ERROR,
} ws_client_result_type_t;

typedef struct {
    const char *uri;
    const char *device_id;
    uint32_t connect_timeout_ms;
    uint32_t io_timeout_ms;
    size_t send_json_buffer_size;
    size_t recv_json_buffer_size;
    size_t pcm_buffer_size;
    cloud_audio_stream_config_t input_audio_config;
    cloud_audio_stream_config_t output_audio_config;
} ws_client_config_t;

typedef struct {
    ws_client_result_type_t type;
    esp_err_t error;

    char device_id[CLOUD_PROTOCOL_DEVICE_ID_MAX_LEN];
    char session_id[CLOUD_PROTOCOL_ID_MAX_LEN];
    char turn_id[CLOUD_PROTOCOL_ID_MAX_LEN];
    char stream_id[CLOUD_PROTOCOL_ID_MAX_LEN];
    char trace_id[CLOUD_PROTOCOL_ID_MAX_LEN];

    bool accepted;
    bool started;

    char event[CLOUD_PROTOCOL_EVENT_MAX_LEN];
    char code[CLOUD_PROTOCOL_CODE_MAX_LEN];
    char message[CLOUD_PROTOCOL_MESSAGE_MAX_LEN];
    char reason[CLOUD_PROTOCOL_REASON_MAX_LEN];
    char data_json[CLOUD_PROTOCOL_DATA_JSON_MAX_LEN];

    char kind[CLOUD_PROTOCOL_KIND_MAX_LEN];
    char text[CLOUD_PROTOCOL_TEXT_MAX_LEN];
    int32_t chunk_index;
    uint32_t duration_ms;
    size_t bytes_len;

    cloud_audio_stream_config_t input_audio_config;
    cloud_audio_stream_config_t output_audio_config;
    cloud_audio_stream_config_t audio_config;

    const uint8_t *pcm;
    size_t pcm_len;
} ws_client_result_t;

void ws_client_config_init_defaults(ws_client_config_t *config);

esp_err_t ws_client_create(ws_client_t **out_client, const ws_client_config_t *config);
void ws_client_destroy(ws_client_t *client);

/*
 * 建立 WebSocket，并完成 connect -> connect_ack 握手。
 * 返回 ESP_OK 表示 out 已填充；具体业务结果由 out->type 表达。
 */
esp_err_t ws_client_connect(ws_client_t *client, ws_client_result_t *out);
esp_err_t ws_client_close(ws_client_t *client);

/* send_* 只发送上行帧，不消费下行；下行统一由 ws_client_recv_next() 顺序读取。 */
esp_err_t ws_client_send_hello(ws_client_t *client, const char *session_id, bool cold_start_warmup);
esp_err_t ws_client_send_audio_turn(ws_client_t *client,
                                    const char *session_id,
                                    const char *turn_id,
                                    const cloud_audio_stream_config_t *cfg,
                                    const void *pcm,
                                    size_t pcm_len,
                                    uint32_t duration_ms);
esp_err_t ws_client_send_audio_control_probe(ws_client_t *client,
                                             const char *session_id,
                                             const char *turn_id,
                                             const cloud_audio_stream_config_t *cfg,
                                             const void *pcm,
                                             size_t pcm_len,
                                             uint32_t duration_ms);
esp_err_t ws_client_send_audio_stream_start(ws_client_t *client,
                                            const char *session_id,
                                            const char *turn_id,
                                            const char *stream_id,
                                            const char *trace_id);
esp_err_t ws_client_send_audio_stream_end(ws_client_t *client,
                                          const char *session_id,
                                          const char *stream_id,
                                          const char *reason);
esp_err_t ws_client_send_binary_stream_chunk(ws_client_t *client,
                                             const void *pcm,
                                             size_t pcm_len);
esp_err_t ws_client_cancel_turn(ws_client_t *client,
                                const char *session_id,
                                const char *turn_id,
                                const char *reason);
esp_err_t ws_client_end_session(ws_client_t *client, const char *session_id, const char *reason);

/*
 * 读取下一条 Cloud 下行结果。
 * audio_chunk 会同步读取紧随其后的 binary PCM，并校验 bytes_len。
 * 独立 binary PCM 帧会直接返回 WS_CLIENT_RESULT_STREAM_DATA。
 */
esp_err_t ws_client_recv_next(ws_client_t *client, ws_client_result_t *out);
esp_err_t ws_client_recv_next_timeout(ws_client_t *client, ws_client_result_t *out, uint32_t timeout_ms);

ws_client_state_t ws_client_get_state(const ws_client_t *client);
esp_err_t ws_client_get_last_error(const ws_client_t *client);

#ifdef WS_CLIENT_TEST_HOOKS
typedef enum {
    WS_CLIENT_TEST_FRAME_TEXT = 0,
    WS_CLIENT_TEST_FRAME_BINARY,
    WS_CLIENT_TEST_FRAME_CLOSE,
    WS_CLIENT_TEST_FRAME_TIMEOUT,
    WS_CLIENT_TEST_FRAME_TRANSPORT_ERROR,
    WS_CLIENT_TEST_FRAME_UNSUPPORTED,
} ws_client_test_frame_type_t;

typedef struct {
    ws_client_test_frame_type_t type;
    const void *data;
    size_t len;
    esp_err_t error;
} ws_client_test_frame_t;

esp_err_t ws_client_test_open(ws_client_t *client);
void ws_client_test_set_frames(ws_client_t *client,
                               const ws_client_test_frame_t *frames,
                               size_t frame_count);
#endif

#ifdef __cplusplus
}
#endif
