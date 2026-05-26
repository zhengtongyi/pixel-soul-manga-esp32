#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define CLOUD_PROTOCOL_AUDIO_FORMAT_MAX_LEN 16
#define CLOUD_PROTOCOL_MEDIA_TYPE_MAX_LEN   16
#define CLOUD_PROTOCOL_DEVICE_ID_MAX_LEN    32
#define CLOUD_PROTOCOL_ID_MAX_LEN           64
#define CLOUD_PROTOCOL_TYPE_MAX_LEN         24
#define CLOUD_PROTOCOL_EVENT_MAX_LEN        32
#define CLOUD_PROTOCOL_CODE_MAX_LEN         48
#define CLOUD_PROTOCOL_MESSAGE_MAX_LEN      128
#define CLOUD_PROTOCOL_REASON_MAX_LEN       64
#define CLOUD_PROTOCOL_TEXT_MAX_LEN         256
#define CLOUD_PROTOCOL_DATA_JSON_MAX_LEN    512
#define CLOUD_PROTOCOL_ERROR_SCOPE_MAX_LEN  24

#define CLOUD_PROTOCOL_VERSION              "ai-session-ws/1"
#define CLOUD_PROTOCOL_DEFAULT_MEDIA_TYPE   "audio"
#define CLOUD_PROTOCOL_DEFAULT_AUDIO_FORMAT "pcm_s16le"
#define CLOUD_PROTOCOL_DEFAULT_SAMPLE_RATE  16000U
#define CLOUD_PROTOCOL_DEFAULT_CHANNELS     1U
#define CLOUD_PROTOCOL_DEFAULT_BITS         16U
#define CLOUD_PROTOCOL_DEFAULT_GAIN_DB      0
#define CLOUD_PROTOCOL_MIN_GAIN_DB          (-24)
#define CLOUD_PROTOCOL_MAX_GAIN_DB          24

typedef struct {
    char media_type[CLOUD_PROTOCOL_MEDIA_TYPE_MAX_LEN];
    char format[CLOUD_PROTOCOL_AUDIO_FORMAT_MAX_LEN];
    uint32_t sample_rate;
    uint8_t channels;
    uint8_t bits_per_sample;
    int8_t gain_db;
} cloud_audio_stream_config_t;

typedef enum {
    CLOUD_PROTOCOL_MSG_UNKNOWN = 0,
    CLOUD_PROTOCOL_MSG_SESSION_START_ACK,
    CLOUD_PROTOCOL_MSG_TURN_NEW,
    CLOUD_PROTOCOL_MSG_OUTPUT_TEXT,
    CLOUD_PROTOCOL_MSG_TURN_DONE,
    CLOUD_PROTOCOL_MSG_SESSION_CLOSE,
    CLOUD_PROTOCOL_MSG_ERROR,
} cloud_protocol_message_type_t;

typedef struct {
    cloud_protocol_message_type_t type;
    char raw_type[CLOUD_PROTOCOL_TYPE_MAX_LEN];

    /* device_id is kept as a local alias for the protocol client_id. */
    char device_id[CLOUD_PROTOCOL_DEVICE_ID_MAX_LEN];
    char client_id[CLOUD_PROTOCOL_DEVICE_ID_MAX_LEN];
    char session_id[CLOUD_PROTOCOL_ID_MAX_LEN];
    char turn_id[CLOUD_PROTOCOL_ID_MAX_LEN];
    char trace_id[CLOUD_PROTOCOL_ID_MAX_LEN];

    bool accepted;
    bool retryable;

    char code[CLOUD_PROTOCOL_CODE_MAX_LEN];
    char message[CLOUD_PROTOCOL_MESSAGE_MAX_LEN];
    char reason[CLOUD_PROTOCOL_REASON_MAX_LEN];
    char scope[CLOUD_PROTOCOL_ERROR_SCOPE_MAX_LEN];
    char data_json[CLOUD_PROTOCOL_DATA_JSON_MAX_LEN];

    char text[CLOUD_PROTOCOL_TEXT_MAX_LEN];
    uint32_t chunk_index;
    size_t bytes_len;

    cloud_audio_stream_config_t input_audio_config;
    cloud_audio_stream_config_t output_audio_config;
    cloud_audio_stream_config_t audio_config;
} cloud_protocol_message_t;

void cloud_protocol_default_audio_config(cloud_audio_stream_config_t *out);

esp_err_t cloud_protocol_build_session_start(char *buf,
                                             size_t buf_size,
                                             const char *client_id,
                                             const cloud_audio_stream_config_t *input_cfg,
                                             const cloud_audio_stream_config_t *output_cfg,
                                             const char *trace_id,
                                             size_t *out_len);
esp_err_t cloud_protocol_build_wake_start(char *buf,
                                          size_t buf_size,
                                          const char *session_id,
                                          const char *reason,
                                          bool cold_start_warmup,
                                          const char *trace_id,
                                          size_t *out_len);
esp_err_t cloud_protocol_build_session_close(char *buf,
                                             size_t buf_size,
                                             const char *session_id,
                                             const char *reason,
                                             const char *trace_id,
                                             size_t *out_len);
esp_err_t cloud_protocol_build_error(char *buf,
                                     size_t buf_size,
                                     const char *code,
                                     const char *message,
                                     bool retryable,
                                     const char *scope,
                                     const char *session_id,
                                     const char *turn_id,
                                     const char *trace_id,
                                     size_t *out_len);

esp_err_t cloud_protocol_parse_text(const char *json, size_t len, cloud_protocol_message_t *out);

#ifdef __cplusplus
}
#endif
