#include "ws_client.h"

#include <stdlib.h>
#include <string.h>

#include "cloud_transport.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static const char *TAG = "ws_client";

struct ws_client {
    char uri[WS_CLIENT_URI_MAX_LEN];
    char device_id[CLOUD_PROTOCOL_DEVICE_ID_MAX_LEN];
    uint32_t connect_timeout_ms;
    uint32_t io_timeout_ms;
    size_t send_json_buffer_size;
    size_t recv_json_buffer_size;
    size_t pcm_buffer_size;
    cloud_audio_stream_config_t input_audio_config;
    cloud_audio_stream_config_t output_audio_config;
    cloud_transport_t *transport;
    ws_client_state_t state;
    esp_err_t last_error;
    char *send_json_buffer;
    char *recv_json_buffer;
    uint8_t *pcm_buffer;
    SemaphoreHandle_t send_lock;
#ifdef WS_CLIENT_TEST_HOOKS
    bool test_open;
    const ws_client_test_frame_t *test_frames;
    size_t test_frame_count;
    size_t test_frame_index;
#endif
};

static bool is_non_empty(const char *value)
{
    return value != NULL && value[0] != '\0';
}

static bool audio_config_equal(const cloud_audio_stream_config_t *lhs,
                               const cloud_audio_stream_config_t *rhs)
{
    return lhs != NULL && rhs != NULL &&
           strcmp(lhs->format, rhs->format) == 0 &&
           lhs->sample_rate == rhs->sample_rate &&
           lhs->channels == rhs->channels &&
           lhs->bits_per_sample == rhs->bits_per_sample &&
           lhs->gain_db == rhs->gain_db;
}

static esp_err_t copy_required_string(char *dst, size_t dst_size, const char *src)
{
    size_t len;

    if (dst == NULL || dst_size == 0 || !is_non_empty(src)) {
        return ESP_ERR_INVALID_ARG;
    }
    len = strlen(src);
    if (len >= dst_size) {
        return ESP_ERR_INVALID_SIZE;
    }
    memcpy(dst, src, len + 1);
    return ESP_OK;
}

static void result_init(ws_client_result_t *out)
{
    if (out == NULL) {
        return;
    }
    memset(out, 0, sizeof(*out));
    out->type = WS_CLIENT_RESULT_NONE;
    out->error = ESP_OK;
}

static void ws_client_destroy_transport(ws_client_t *client)
{
    if (client == NULL || client->transport == NULL) {
        return;
    }
    cloud_transport_destroy(client->transport);
    client->transport = NULL;
}

static void ws_client_close_transport(ws_client_t *client)
{
    if (client == NULL || client->transport == NULL) {
        return;
    }
    (void)cloud_transport_close(client->transport);
}

static void ws_client_enter_closed(ws_client_t *client, esp_err_t err)
{
    if (client == NULL) {
        return;
    }
    ws_client_close_transport(client);
    client->state = WS_CLIENT_STATE_CLOSED;
    client->last_error = err;
}

static void ws_client_enter_error(ws_client_t *client, esp_err_t err)
{
    if (client == NULL) {
        return;
    }
    ws_client_close_transport(client);
    client->state = WS_CLIENT_STATE_ERROR;
    client->last_error = err;
}

static esp_err_t require_connected(ws_client_t *client)
{
    if (client == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (client->state != WS_CLIENT_STATE_CONNECTED || client->transport == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    return ESP_OK;
}

static esp_err_t lock_send(ws_client_t *client)
{
    if (client == NULL || client->send_lock == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    xSemaphoreTake(client->send_lock, portMAX_DELAY);
    return ESP_OK;
}

static void unlock_send(ws_client_t *client)
{
    if (client != NULL && client->send_lock != NULL) {
        xSemaphoreGive(client->send_lock);
    }
}

static void result_set_simple(ws_client_result_t *out,
                              ws_client_result_type_t type,
                              esp_err_t err)
{
    result_init(out);
    out->type = type;
    out->error = err;
}

static void copy_protocol_message(ws_client_result_t *out,
                                  const cloud_protocol_message_t *msg,
                                  ws_client_result_type_t type)
{
    result_init(out);
    out->type = type;
    out->error = ESP_OK;
    out->accepted = msg->accepted;
    out->started = msg->started;
    memcpy(out->device_id, msg->device_id, sizeof(out->device_id));
    memcpy(out->session_id, msg->session_id, sizeof(out->session_id));
    memcpy(out->turn_id, msg->turn_id, sizeof(out->turn_id));
    memcpy(out->stream_id, msg->stream_id, sizeof(out->stream_id));
    memcpy(out->trace_id, msg->trace_id, sizeof(out->trace_id));
    memcpy(out->event, msg->event, sizeof(out->event));
    memcpy(out->code, msg->code, sizeof(out->code));
    memcpy(out->message, msg->message, sizeof(out->message));
    memcpy(out->reason, msg->reason, sizeof(out->reason));
    memcpy(out->data_json, msg->data_json, sizeof(out->data_json));
    memcpy(out->kind, msg->kind, sizeof(out->kind));
    memcpy(out->text, msg->text, sizeof(out->text));
    out->chunk_index = msg->chunk_index;
    out->duration_ms = msg->duration_ms;
    out->bytes_len = msg->bytes_len;
    out->input_audio_config = msg->input_audio_config;
    out->output_audio_config = msg->output_audio_config;
    out->audio_config = msg->audio_config;
}

static esp_err_t fill_transport_result(ws_client_t *client,
                                       ws_client_result_t *out,
                                       esp_err_t err)
{
    if (err == ESP_ERR_TIMEOUT) {
        client->last_error = ESP_ERR_TIMEOUT;
        result_set_simple(out, WS_CLIENT_RESULT_TIMEOUT, ESP_ERR_TIMEOUT);
        return ESP_OK;
    }
    if (err == ESP_ERR_INVALID_STATE) {
        ws_client_enter_closed(client, ESP_ERR_INVALID_STATE);
        result_set_simple(out, WS_CLIENT_RESULT_TRANSPORT_CLOSED, ESP_ERR_INVALID_STATE);
        return ESP_OK;
    }

    ws_client_enter_error(client, err);
    result_set_simple(out, WS_CLIENT_RESULT_TRANSPORT_ERROR, err);
    return ESP_OK;
}

static esp_err_t fill_protocol_error(ws_client_t *client,
                                     ws_client_result_t *out,
                                     esp_err_t err)
{
    ws_client_enter_error(client, err);
    result_set_simple(out, WS_CLIENT_RESULT_PROTOCOL_ERROR, err);
    return ESP_OK;
}

static esp_err_t recv_next_frame(ws_client_t *client,
                                 cloud_transport_frame_t *frame,
                                 ws_client_result_t *out,
                                 uint32_t timeout_ms)
{
    esp_err_t ret;

#ifdef WS_CLIENT_TEST_HOOKS
    if (client->test_open) {
        (void)timeout_ms;
        memset(frame, 0, sizeof(*frame));
        if (client->test_frame_index >= client->test_frame_count) {
            return fill_transport_result(client, out, ESP_ERR_TIMEOUT);
        }

        const ws_client_test_frame_t *test_frame = &client->test_frames[client->test_frame_index++];
        if (test_frame->type == WS_CLIENT_TEST_FRAME_TIMEOUT) {
            return fill_transport_result(client, out, ESP_ERR_TIMEOUT);
        }
        if (test_frame->type == WS_CLIENT_TEST_FRAME_TRANSPORT_ERROR) {
            return fill_transport_result(client,
                                         out,
                                         test_frame->error == ESP_OK ? ESP_FAIL : test_frame->error);
        }
        if (test_frame->type == WS_CLIENT_TEST_FRAME_CLOSE) {
            frame->type = CLOUD_TRANSPORT_FRAME_CLOSE;
            return ESP_OK;
        }
        if (test_frame->type == WS_CLIENT_TEST_FRAME_UNSUPPORTED) {
            frame->type = CLOUD_TRANSPORT_FRAME_NONE;
            frame->payload_len = test_frame->len;
            frame->bytes_read = test_frame->len;
            return ESP_OK;
        }
        if (test_frame->data == NULL || test_frame->len == 0) {
            return fill_protocol_error(client, out, ESP_ERR_INVALID_ARG);
        }
        if (test_frame->len > client->pcm_buffer_size) {
            return fill_transport_result(client, out, ESP_ERR_INVALID_SIZE);
        }

        memcpy(client->pcm_buffer, test_frame->data, test_frame->len);
        frame->type = test_frame->type == WS_CLIENT_TEST_FRAME_TEXT ?
            CLOUD_TRANSPORT_FRAME_TEXT : CLOUD_TRANSPORT_FRAME_BINARY;
        frame->payload_len = test_frame->len;
        frame->bytes_read = test_frame->len;
        return ESP_OK;
    }
#endif

    /* 先按最大 PCM buffer 接完整 frame，再按 text/binary 分发，避免独立 PCM 被误判协议错。 */
    ret = cloud_transport_recv(client->transport,
                               frame,
                               client->pcm_buffer,
                               client->pcm_buffer_size,
                               timeout_ms);
    if (ret != ESP_OK) {
        return fill_transport_result(client, out, ret);
    }
    if (frame->type == CLOUD_TRANSPORT_FRAME_CLOSE) {
        ws_client_enter_closed(client, ESP_ERR_INVALID_STATE);
        result_set_simple(out, WS_CLIENT_RESULT_TRANSPORT_CLOSED, ESP_ERR_INVALID_STATE);
        return ESP_OK;
    }
    return ESP_OK;
}

static esp_err_t fill_stream_data_result(ws_client_t *client,
                                         const cloud_transport_frame_t *frame,
                                         ws_client_result_t *out)
{
    result_init(out);
    out->type = WS_CLIENT_RESULT_STREAM_DATA;
    out->error = ESP_OK;
    out->bytes_len = frame->bytes_read;
    out->audio_config = client->output_audio_config;
    out->pcm = client->pcm_buffer;
    out->pcm_len = frame->bytes_read;

    ESP_LOGD(TAG, "recv stream PCM bytes=%u", (unsigned)frame->bytes_read);
    client->last_error = ESP_OK;
    return ESP_OK;
}

static esp_err_t parse_text_frame(ws_client_t *client,
                                  const cloud_transport_frame_t *frame,
                                  cloud_protocol_message_t *msg,
                                  ws_client_result_t *out)
{
    esp_err_t ret;

    ret = cloud_protocol_parse_text((const char *)client->pcm_buffer, frame->bytes_read, msg);
    if (ret != ESP_OK || msg->type == CLOUD_PROTOCOL_MSG_UNKNOWN) {
        return fill_protocol_error(client, out, ret == ESP_OK ? ESP_ERR_INVALID_RESPONSE : ret);
    }
    return ESP_OK;
}

static esp_err_t recv_audio_binary(ws_client_t *client,
                                   const cloud_protocol_message_t *msg,
                                   ws_client_result_t *out)
{
    cloud_transport_frame_t frame;
    esp_err_t ret;

    /* Cloud 每个 audio_chunk 后跟一帧完整 PCM；超过本地缓冲会直接破坏协议同步。 */
    if (msg->bytes_len > client->pcm_buffer_size) {
        ESP_LOGE(TAG,
                 "audio_chunk too large bytes_len=%u pcm_buffer_size=%u session=%s turn=%s text=%s",
                 (unsigned)msg->bytes_len,
                 (unsigned)client->pcm_buffer_size,
                 msg->session_id,
                 msg->turn_id,
                 msg->text);
        return fill_protocol_error(client, out, ESP_ERR_INVALID_SIZE);
    }

#ifdef WS_CLIENT_TEST_HOOKS
    if (client->test_open) {
        ret = recv_next_frame(client, &frame, out, client->io_timeout_ms);
        if (ret == ESP_OK && out->type == WS_CLIENT_RESULT_TIMEOUT) {
            return fill_protocol_error(client, out, ESP_ERR_TIMEOUT);
        }
    } else
#endif
    {
        ret = cloud_transport_recv(client->transport,
                                   &frame,
                                   client->pcm_buffer,
                                   client->pcm_buffer_size,
                                   client->io_timeout_ms);
    }
    if (ret != ESP_OK) {
        if (ret == ESP_ERR_INVALID_SIZE) {
            ESP_LOGE(TAG,
                     "audio binary frame too large expected_bytes=%u pcm_buffer_size=%u session=%s turn=%s",
                     (unsigned)msg->bytes_len,
                     (unsigned)client->pcm_buffer_size,
                     msg->session_id,
                     msg->turn_id);
        }
        if (ret == ESP_ERR_TIMEOUT) {
            return fill_protocol_error(client, out, ESP_ERR_TIMEOUT);
        }
        return fill_transport_result(client, out, ret);
    }
    if (out->type != WS_CLIENT_RESULT_NONE) {
        return ESP_OK;
    }
    if (frame.type == CLOUD_TRANSPORT_FRAME_CLOSE) {
        ws_client_enter_closed(client, ESP_ERR_INVALID_STATE);
        result_set_simple(out, WS_CLIENT_RESULT_TRANSPORT_CLOSED, ESP_ERR_INVALID_STATE);
        return ESP_OK;
    }
    if (frame.type != CLOUD_TRANSPORT_FRAME_BINARY || frame.bytes_read != msg->bytes_len) {
        return fill_protocol_error(client, out, ESP_ERR_INVALID_RESPONSE);
    }

    copy_protocol_message(out, msg, WS_CLIENT_RESULT_AUDIO_CHUNK);
    out->pcm = client->pcm_buffer;
    out->pcm_len = frame.bytes_read;
    ESP_LOGI(TAG,
             "recv audio_chunk chunk=%ld bytes_len=%u binary_bytes=%u session=%s turn=%s text=%s",
             (long)msg->chunk_index,
             (unsigned)msg->bytes_len,
             (unsigned)frame.bytes_read,
             msg->session_id,
             msg->turn_id,
             msg->text);
    client->last_error = ESP_OK;
    return ESP_OK;
}

static esp_err_t message_to_result(ws_client_t *client,
                                   const cloud_protocol_message_t *msg,
                                   ws_client_result_t *out)
{
    switch (msg->type) {
    case CLOUD_PROTOCOL_MSG_CONNECT_ACK:
        copy_protocol_message(out, msg, WS_CLIENT_RESULT_CONNECT_ACK);
        client->last_error = ESP_OK;
        return ESP_OK;
    case CLOUD_PROTOCOL_MSG_HELLO_ACK:
        copy_protocol_message(out, msg, WS_CLIENT_RESULT_HELLO_ACK);
        client->last_error = ESP_OK;
        return ESP_OK;
    case CLOUD_PROTOCOL_MSG_EVENT:
        copy_protocol_message(out, msg, WS_CLIENT_RESULT_EVENT);
        client->last_error = ESP_OK;
        return ESP_OK;
    case CLOUD_PROTOCOL_MSG_AUDIO_CHUNK:
        return recv_audio_binary(client, msg, out);
    case CLOUD_PROTOCOL_MSG_ERROR:
        copy_protocol_message(out, msg, WS_CLIENT_RESULT_CLOUD_ERROR);
        client->last_error = ESP_OK;
        return ESP_OK;
    case CLOUD_PROTOCOL_MSG_DISCONNECT:
        copy_protocol_message(out, msg, WS_CLIENT_RESULT_DISCONNECT);
        ws_client_enter_closed(client, ESP_OK);
        return ESP_OK;
    case CLOUD_PROTOCOL_MSG_UNKNOWN:
    default:
        return fill_protocol_error(client, out, ESP_ERR_INVALID_RESPONSE);
    }
}

static esp_err_t ws_client_recv_message_timeout(ws_client_t *client,
                                                ws_client_result_t *out,
                                                uint32_t timeout_ms)
{
    cloud_protocol_message_t msg;
    cloud_transport_frame_t frame;
    esp_err_t ret;

    ret = recv_next_frame(client, &frame, out, timeout_ms);
    if (ret != ESP_OK || out->type != WS_CLIENT_RESULT_NONE) {
        return ret;
    }
    if (frame.type == CLOUD_TRANSPORT_FRAME_BINARY) {
        return fill_stream_data_result(client, &frame, out);
    }
    if (frame.type != CLOUD_TRANSPORT_FRAME_TEXT) {
        return fill_protocol_error(client, out, ESP_ERR_INVALID_RESPONSE);
    }

    ret = parse_text_frame(client, &frame, &msg, out);
    if (ret != ESP_OK || out->type != WS_CLIENT_RESULT_NONE) {
        return ret;
    }
    return message_to_result(client, &msg, out);
}

static esp_err_t ws_client_recv_message(ws_client_t *client, ws_client_result_t *out)
{
    return ws_client_recv_message_timeout(client, out, client->io_timeout_ms);
}

static esp_err_t validate_connect_ack(ws_client_t *client, ws_client_result_t *out)
{
    if (out->type == WS_CLIENT_RESULT_CLOUD_ERROR ||
        out->type == WS_CLIENT_RESULT_DISCONNECT ||
        out->type == WS_CLIENT_RESULT_TIMEOUT ||
        out->type == WS_CLIENT_RESULT_TRANSPORT_CLOSED ||
        out->type == WS_CLIENT_RESULT_TRANSPORT_ERROR ||
        out->type == WS_CLIENT_RESULT_PROTOCOL_ERROR) {
        return ESP_OK;
    }
    if (out->type != WS_CLIENT_RESULT_CONNECT_ACK ||
        !out->accepted ||
        strcmp(out->device_id, client->device_id) != 0 ||
        !audio_config_equal(&out->input_audio_config, &client->input_audio_config) ||
        !audio_config_equal(&out->output_audio_config, &client->output_audio_config)) {
        return fill_protocol_error(client, out, ESP_ERR_INVALID_RESPONSE);
    }

    client->state = WS_CLIENT_STATE_CONNECTED;
    client->last_error = ESP_OK;
    return ESP_OK;
}

void ws_client_config_init_defaults(ws_client_config_t *config)
{
    if (config == NULL) {
        return;
    }
    memset(config, 0, sizeof(*config));
    config->connect_timeout_ms = WS_CLIENT_DEFAULT_CONNECT_TIMEOUT_MS;
    config->io_timeout_ms = WS_CLIENT_DEFAULT_IO_TIMEOUT_MS;
    config->send_json_buffer_size = WS_CLIENT_DEFAULT_SEND_JSON_BUFFER_SIZE;
    config->recv_json_buffer_size = WS_CLIENT_DEFAULT_RECV_JSON_BUFFER_SIZE;
    config->pcm_buffer_size = WS_CLIENT_DEFAULT_PCM_BUFFER_SIZE;
    cloud_protocol_default_audio_config(&config->input_audio_config);
    cloud_protocol_default_audio_config(&config->output_audio_config);
}

esp_err_t ws_client_create(ws_client_t **out_client, const ws_client_config_t *config)
{
    ws_client_t *client;
    esp_err_t ret;

    if (out_client == NULL || config == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    *out_client = NULL;
    if (!is_non_empty(config->uri) || !is_non_empty(config->device_id) ||
        config->send_json_buffer_size == 0 ||
        config->recv_json_buffer_size == 0 ||
        config->pcm_buffer_size == 0) {
        return ESP_ERR_INVALID_ARG;
    }

    client = calloc(1, sizeof(*client));
    if (client == NULL) {
        return ESP_ERR_NO_MEM;
    }

    ret = copy_required_string(client->uri, sizeof(client->uri), config->uri);
    if (ret == ESP_OK) {
        ret = copy_required_string(client->device_id, sizeof(client->device_id), config->device_id);
    }
    if (ret != ESP_OK) {
        free(client);
        return ret;
    }

    client->connect_timeout_ms = config->connect_timeout_ms;
    client->io_timeout_ms = config->io_timeout_ms;
    client->send_json_buffer_size = config->send_json_buffer_size;
    client->recv_json_buffer_size = config->recv_json_buffer_size;
    client->pcm_buffer_size = config->pcm_buffer_size;
    client->input_audio_config = config->input_audio_config;
    client->output_audio_config = config->output_audio_config;
    client->state = WS_CLIENT_STATE_IDLE;
    client->last_error = ESP_OK;

    client->send_json_buffer = malloc(client->send_json_buffer_size);
    client->recv_json_buffer = malloc(client->recv_json_buffer_size);
    client->pcm_buffer = malloc(client->pcm_buffer_size);
    client->send_lock = xSemaphoreCreateMutex();
    if (client->send_json_buffer == NULL ||
        client->recv_json_buffer == NULL ||
        client->pcm_buffer == NULL ||
        client->send_lock == NULL) {
        ws_client_destroy(client);
        return ESP_ERR_NO_MEM;
    }

    *out_client = client;
    return ESP_OK;
}

void ws_client_destroy(ws_client_t *client)
{
    if (client == NULL) {
        return;
    }
    ws_client_destroy_transport(client);
    free(client->send_json_buffer);
    free(client->recv_json_buffer);
    free(client->pcm_buffer);
    if (client->send_lock != NULL) {
        vSemaphoreDelete(client->send_lock);
    }
    free(client);
}

esp_err_t ws_client_connect(ws_client_t *client, ws_client_result_t *out)
{
    cloud_transport_config_t transport_config;
    size_t json_len;
    esp_err_t ret;

    if (client == NULL || out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    result_init(out);
    if (client->state == WS_CLIENT_STATE_CONNECTED ||
        client->state == WS_CLIENT_STATE_CONNECTING) {
        return ESP_ERR_INVALID_STATE;
    }

    ws_client_destroy_transport(client);
    client->state = WS_CLIENT_STATE_CONNECTING;
    client->last_error = ESP_OK;

    ret = cloud_transport_create(&client->transport);
    if (ret != ESP_OK) {
        ws_client_enter_error(client, ret);
        return ret;
    }

    transport_config.uri = client->uri;
    transport_config.connect_timeout_ms = client->connect_timeout_ms;
    ret = cloud_transport_connect(client->transport, &transport_config);
    if (ret != ESP_OK) {
        ws_client_enter_error(client, ret);
        result_set_simple(out, WS_CLIENT_RESULT_TRANSPORT_ERROR, ret);
        return ESP_OK;
    }

    client->state = WS_CLIENT_STATE_CONNECTED;
    ret = cloud_protocol_build_connect(client->send_json_buffer,
                                       client->send_json_buffer_size,
                                       client->device_id,
                                       &client->input_audio_config,
                                       &client->output_audio_config,
                                       NULL,
                                       &json_len);
    if (ret != ESP_OK) {
        return fill_protocol_error(client, out, ret);
    }

    ret = cloud_transport_send_text(client->transport, client->send_json_buffer, json_len, client->io_timeout_ms);
    if (ret != ESP_OK) {
        ws_client_enter_error(client, ret);
        result_set_simple(out, WS_CLIENT_RESULT_TRANSPORT_ERROR, ret);
        return ESP_OK;
    }

    ret = ws_client_recv_message(client, out);
    if (ret != ESP_OK) {
        return ret;
    }
    return validate_connect_ack(client, out);
}

esp_err_t ws_client_close(ws_client_t *client)
{
    if (client == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    ws_client_enter_closed(client, ESP_OK);
    return ESP_OK;
}

esp_err_t ws_client_send_hello(ws_client_t *client, const char *session_id, bool cold_start_warmup)
{
    size_t json_len;
    esp_err_t ret;

    ret = lock_send(client);
    if (ret != ESP_OK) {
        return ret;
    }
    ret = require_connected(client);
    if (ret != ESP_OK) {
        unlock_send(client);
        return ret;
    }
    ret = cloud_protocol_build_hello(client->send_json_buffer,
                                     client->send_json_buffer_size,
                                     session_id,
                                     cold_start_warmup,
                                     NULL,
                                     &json_len);
    if (ret != ESP_OK) {
        unlock_send(client);
        return ret;
    }
    ret = cloud_transport_send_text(client->transport, client->send_json_buffer, json_len, client->io_timeout_ms);
    if (ret != ESP_OK) {
        ws_client_enter_error(client, ret);
    }
    unlock_send(client);
    return ret;
}

static esp_err_t ws_client_send_audio_with_purpose(ws_client_t *client,
                                                   const char *session_id,
                                                   const char *turn_id,
                                                   const cloud_audio_stream_config_t *cfg,
                                                   const void *pcm,
                                                   size_t pcm_len,
                                                   uint32_t duration_ms,
                                                   const char *purpose)
{
    size_t json_len;
    esp_err_t ret;

    ret = lock_send(client);
    if (ret != ESP_OK) {
        return ret;
    }
    ret = require_connected(client);
    if (ret != ESP_OK) {
        unlock_send(client);
        return ret;
    }
    if (pcm == NULL || pcm_len == 0) {
        unlock_send(client);
        return ESP_ERR_INVALID_ARG;
    }

    ret = cloud_protocol_build_audio_with_purpose(client->send_json_buffer,
                                                  client->send_json_buffer_size,
                                                  session_id,
                                                  turn_id,
                                                  cfg,
                                                  pcm_len,
                                                  duration_ms,
                                                  purpose,
                                                   NULL,
                                                   &json_len);
    if (ret != ESP_OK) {
        unlock_send(client);
        return ret;
    }

    /* 阶段 1：先发 JSON metadata；阶段 2：紧随 binary PCM，避免 Cloud 读流错位。 */
    ret = cloud_transport_send_text(client->transport, client->send_json_buffer, json_len, client->io_timeout_ms);
    if (ret == ESP_OK) {
        ret = cloud_transport_send_binary(client->transport, pcm, pcm_len, client->io_timeout_ms);
    }
    if (ret != ESP_OK) {
        ws_client_enter_error(client, ret);
    }
    unlock_send(client);
    return ret;
}

esp_err_t ws_client_send_audio_turn(ws_client_t *client,
                                    const char *session_id,
                                    const char *turn_id,
                                    const cloud_audio_stream_config_t *cfg,
                                    const void *pcm,
                                    size_t pcm_len,
                                    uint32_t duration_ms)
{
    return ws_client_send_audio_with_purpose(client,
                                             session_id,
                                             turn_id,
                                             cfg,
                                             pcm,
                                             pcm_len,
                                             duration_ms,
                                             NULL);
}

esp_err_t ws_client_send_audio_control_probe(ws_client_t *client,
                                             const char *session_id,
                                             const char *turn_id,
                                             const cloud_audio_stream_config_t *cfg,
                                             const void *pcm,
                                             size_t pcm_len,
                                             uint32_t duration_ms)
{
    return ws_client_send_audio_with_purpose(client,
                                             session_id,
                                             turn_id,
                                             cfg,
                                             pcm,
                                             pcm_len,
                                             duration_ms,
                                              CLOUD_PROTOCOL_AUDIO_PURPOSE_CONTROL_PROBE);
}

esp_err_t ws_client_send_audio_stream_start(ws_client_t *client,
                                            const char *session_id,
                                            const char *turn_id,
                                            const char *stream_id,
                                            const char *trace_id)
{
    size_t json_len;
    esp_err_t ret;

    ret = lock_send(client);
    if (ret != ESP_OK) {
        return ret;
    }
    ret = require_connected(client);
    if (ret != ESP_OK) {
        unlock_send(client);
        return ret;
    }

    ret = cloud_protocol_build_audio_stream_start(client->send_json_buffer,
                                                  client->send_json_buffer_size,
                                                  session_id,
                                                  turn_id,
                                                  stream_id,
                                                  trace_id,
                                                  &json_len);
    if (ret != ESP_OK) {
        unlock_send(client);
        return ret;
    }

    ret = cloud_transport_send_text(client->transport,
                                    client->send_json_buffer,
                                    json_len,
                                    client->io_timeout_ms);
    if (ret != ESP_OK) {
        ws_client_enter_error(client, ret);
    }
    unlock_send(client);
    return ret;
}

esp_err_t ws_client_send_audio_stream_end(ws_client_t *client,
                                          const char *session_id,
                                          const char *stream_id,
                                          const char *reason)
{
    size_t json_len;
    esp_err_t ret;

    ret = lock_send(client);
    if (ret != ESP_OK) {
        return ret;
    }
    ret = require_connected(client);
    if (ret != ESP_OK) {
        unlock_send(client);
        return ret;
    }

    ret = cloud_protocol_build_audio_stream_end(client->send_json_buffer,
                                                client->send_json_buffer_size,
                                                session_id,
                                                stream_id,
                                                reason,
                                                &json_len);
    if (ret != ESP_OK) {
        unlock_send(client);
        return ret;
    }

    ret = cloud_transport_send_text(client->transport,
                                    client->send_json_buffer,
                                    json_len,
                                    client->io_timeout_ms);
    if (ret != ESP_OK) {
        ws_client_enter_error(client, ret);
    }
    unlock_send(client);
    return ret;
}

esp_err_t ws_client_send_binary_stream_chunk(ws_client_t *client,
                                             const void *pcm,
                                             size_t pcm_len)
{
    esp_err_t ret;

    ret = lock_send(client);
    if (ret != ESP_OK) {
        return ret;
    }
    ret = require_connected(client);
    if (ret != ESP_OK) {
        unlock_send(client);
        return ret;
    }
    if (pcm == NULL || pcm_len == 0) {
        unlock_send(client);
        return ESP_ERR_INVALID_ARG;
    }

    ret = cloud_transport_send_binary(client->transport, pcm, pcm_len, client->io_timeout_ms);
    if (ret != ESP_OK) {
        ws_client_enter_error(client, ret);
    }
    unlock_send(client);
    return ret;
}

esp_err_t ws_client_cancel_turn(ws_client_t *client,
                                const char *session_id,
                                const char *turn_id,
                                const char *reason)
{
    size_t json_len;
    esp_err_t ret;

    ret = lock_send(client);
    if (ret != ESP_OK) {
        return ret;
    }
    ret = require_connected(client);
    if (ret != ESP_OK) {
        unlock_send(client);
        return ret;
    }
    ret = cloud_protocol_build_cancel(client->send_json_buffer,
                                      client->send_json_buffer_size,
                                      session_id,
                                      turn_id,
                                      reason,
                                      NULL,
                                      &json_len);
    if (ret != ESP_OK) {
        unlock_send(client);
        return ret;
    }
    ret = cloud_transport_send_text(client->transport, client->send_json_buffer, json_len, client->io_timeout_ms);
    if (ret != ESP_OK) {
        ws_client_enter_error(client, ret);
    }
    unlock_send(client);
    return ret;
}

esp_err_t ws_client_end_session(ws_client_t *client, const char *session_id, const char *reason)
{
    size_t json_len;
    esp_err_t ret;

    ret = lock_send(client);
    if (ret != ESP_OK) {
        return ret;
    }
    ret = require_connected(client);
    if (ret != ESP_OK) {
        unlock_send(client);
        return ret;
    }
    ret = cloud_protocol_build_end(client->send_json_buffer,
                                   client->send_json_buffer_size,
                                   session_id,
                                   reason,
                                   NULL,
                                   &json_len);
    if (ret != ESP_OK) {
        unlock_send(client);
        return ret;
    }
    ret = cloud_transport_send_text(client->transport, client->send_json_buffer, json_len, client->io_timeout_ms);
    if (ret != ESP_OK) {
        ws_client_enter_error(client, ret);
        unlock_send(client);
        return ret;
    }
    ws_client_enter_closed(client, ESP_OK);
    unlock_send(client);
    return ESP_OK;
}

esp_err_t ws_client_recv_next(ws_client_t *client, ws_client_result_t *out)
{
    if (client == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    return ws_client_recv_next_timeout(client, out, client->io_timeout_ms);
}

esp_err_t ws_client_recv_next_timeout(ws_client_t *client, ws_client_result_t *out, uint32_t timeout_ms)
{
    esp_err_t ret;

    if (client == NULL || out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    result_init(out);
#ifdef WS_CLIENT_TEST_HOOKS
    if (client->test_open && client->state == WS_CLIENT_STATE_CONNECTED) {
        return ws_client_recv_message_timeout(client, out, timeout_ms);
    }
#endif
    ret = require_connected(client);
    if (ret != ESP_OK) {
        return ret;
    }
    return ws_client_recv_message_timeout(client, out, timeout_ms);
}

ws_client_state_t ws_client_get_state(const ws_client_t *client)
{
    if (client == NULL) {
        return WS_CLIENT_STATE_ERROR;
    }
    return client->state;
}

esp_err_t ws_client_get_last_error(const ws_client_t *client)
{
    if (client == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    return client->last_error;
}

#ifdef WS_CLIENT_TEST_HOOKS
esp_err_t ws_client_test_open(ws_client_t *client)
{
    if (client == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    client->test_open = true;
    client->state = WS_CLIENT_STATE_CONNECTED;
    client->last_error = ESP_OK;
    return ESP_OK;
}

void ws_client_test_set_frames(ws_client_t *client,
                               const ws_client_test_frame_t *frames,
                               size_t frame_count)
{
    if (client == NULL) {
        return;
    }
    client->test_frames = frames;
    client->test_frame_count = frame_count;
    client->test_frame_index = 0;
}
#endif
