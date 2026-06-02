#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PROTOCOL_VERSION "ai-session-ws/1"
#define PROTOCOL_JSON_MAX_LEN 1024U

#define PROTOCOL_ID_MAX_LEN      64U
#define PROTOCOL_REASON_MAX_LEN  32U
#define PROTOCOL_TEXT_MAX_LEN    256U
#define PROTOCOL_CODE_MAX_LEN    40U
#define PROTOCOL_MESSAGE_MAX_LEN 128U
#define PROTOCOL_SCOPE_MAX_LEN   16U
#define PROTOCOL_MEDIA_MAX_LEN   16U

typedef enum {
    PROTOCOL_MSG_UNKNOWN = 0,
    PROTOCOL_MSG_SESSION_START,
    PROTOCOL_MSG_SESSION_START_ACK,
    PROTOCOL_MSG_WAKE_START,
    PROTOCOL_MSG_TURN_NEW,
    PROTOCOL_MSG_OUTPUT_TEXT,
    PROTOCOL_MSG_TURN_DONE,
    PROTOCOL_MSG_SESSION_CLOSE,
    PROTOCOL_MSG_ERROR,
    PROTOCOL_MSG_TURN_TERMINATE,
    PROTOCOL_MSG_TURN_TERMINATE_ACK,
} protocol_msg_type_t;

typedef struct {
    char media_type[PROTOCOL_MEDIA_MAX_LEN];
    char format[PROTOCOL_MEDIA_MAX_LEN];
    int sample_rate;
    int channels;
    int bits_per_sample;
} protocol_media_config_t;

typedef struct {
    char code[PROTOCOL_CODE_MAX_LEN];
    char message[PROTOCOL_MESSAGE_MAX_LEN];
    bool retryable;
    char scope[PROTOCOL_SCOPE_MAX_LEN];
} protocol_error_t;

typedef struct {
    protocol_msg_type_t type;
    bool accepted;
    char client_id[PROTOCOL_ID_MAX_LEN];
    char session_id[PROTOCOL_ID_MAX_LEN];
    char turn_id[PROTOCOL_ID_MAX_LEN];
    char trace_id[PROTOCOL_ID_MAX_LEN];
    char reason[PROTOCOL_REASON_MAX_LEN];
    int chunk_index;
    char text[PROTOCOL_TEXT_MAX_LEN];
    double confidence;
    int output_text_chunks;
    int output_binary_chunks;
    protocol_media_config_t input_media_config;
    protocol_media_config_t output_media_config;
    protocol_error_t error;
} protocol_message_t;

esp_err_t protocol_build_session_start(const char *client_id,
                                       const char *trace_id,
                                       char *out,
                                       size_t out_size,
                                       size_t *out_len);

esp_err_t protocol_build_wake_start(const char *session_id,
                                    const char *trace_id,
                                    const char *reason,
                                    bool cold_start_warmup,
                                    char *out,
                                    size_t out_size,
                                    size_t *out_len);

esp_err_t protocol_build_session_close(const char *session_id,
                                       const char *trace_id,
                                       const char *reason,
                                       char *out,
                                       size_t out_size,
                                       size_t *out_len);

esp_err_t protocol_build_turn_terminate(const char *session_id,
                                        const char *turn_id,
                                        const char *trace_id,
                                        const char *reason,
                                        char *out,
                                        size_t out_size,
                                        size_t *out_len);

esp_err_t protocol_build_error(const protocol_error_t *error,
                               const char *session_id,
                               const char *turn_id,
                               const char *trace_id,
                               char *out,
                               size_t out_size,
                               size_t *out_len);

esp_err_t protocol_parse_text(const char *json, size_t len, protocol_message_t *out, protocol_error_t *error);

#ifdef __cplusplus
}
#endif
