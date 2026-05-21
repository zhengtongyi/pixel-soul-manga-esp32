#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define CLOUD_PROTOCOL_AUDIO_FORMAT_MAX_LEN 16
#define CLOUD_PROTOCOL_DEVICE_ID_MAX_LEN    32
#define CLOUD_PROTOCOL_ID_MAX_LEN           64
#define CLOUD_PROTOCOL_TYPE_MAX_LEN         24
#define CLOUD_PROTOCOL_EVENT_MAX_LEN        32
#define CLOUD_PROTOCOL_CODE_MAX_LEN         48
#define CLOUD_PROTOCOL_MESSAGE_MAX_LEN      128
#define CLOUD_PROTOCOL_REASON_MAX_LEN       64
#define CLOUD_PROTOCOL_KIND_MAX_LEN         32
#define CLOUD_PROTOCOL_TEXT_MAX_LEN         256
#define CLOUD_PROTOCOL_DATA_JSON_MAX_LEN    512

#define CLOUD_PROTOCOL_DEFAULT_AUDIO_FORMAT "pcm_s16le"
#define CLOUD_PROTOCOL_DEFAULT_SAMPLE_RATE  16000U
#define CLOUD_PROTOCOL_DEFAULT_CHANNELS     1U
#define CLOUD_PROTOCOL_DEFAULT_BITS         16U
#define CLOUD_PROTOCOL_DEFAULT_GAIN_DB      0
#define CLOUD_PROTOCOL_MIN_GAIN_DB          (-24)
#define CLOUD_PROTOCOL_MAX_GAIN_DB          24
#define CLOUD_PROTOCOL_AUDIO_PURPOSE_TURN          "turn"
#define CLOUD_PROTOCOL_AUDIO_PURPOSE_CONTROL_PROBE "control_probe"

typedef struct {
    char format[CLOUD_PROTOCOL_AUDIO_FORMAT_MAX_LEN];
    uint32_t sample_rate;
    uint8_t channels;
    uint8_t bits_per_sample;
    int8_t gain_db;
} cloud_audio_stream_config_t;

typedef enum {
    CLOUD_PROTOCOL_MSG_UNKNOWN = 0,
    CLOUD_PROTOCOL_MSG_CONNECT_ACK,
    CLOUD_PROTOCOL_MSG_HELLO_ACK,
    CLOUD_PROTOCOL_MSG_EVENT,
    CLOUD_PROTOCOL_MSG_AUDIO_CHUNK,
    CLOUD_PROTOCOL_MSG_ERROR,
    CLOUD_PROTOCOL_MSG_DISCONNECT,
} cloud_protocol_message_type_t;

typedef struct {
    cloud_protocol_message_type_t type;
    char raw_type[CLOUD_PROTOCOL_TYPE_MAX_LEN];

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
} cloud_protocol_message_t;

/* 填充设备侧首版默认音频能力：pcm_s16le / 16000Hz / mono / 16-bit。 */
void cloud_protocol_default_audio_config(cloud_audio_stream_config_t *out);

/* 构造连接首帧；只生成 JSON text，不建立网络连接。 */
esp_err_t cloud_protocol_build_connect(char *buf,
                                       size_t buf_size,
                                       const char *device_id,
                                       const cloud_audio_stream_config_t *input_cfg,
                                       const cloud_audio_stream_config_t *output_cfg,
                                       const char *trace_id,
                                       size_t *out_len);
/* 构造唤醒/建会话帧；session_id 必须由设备侧调用方提供。 */
esp_err_t cloud_protocol_build_hello(char *buf,
                                     size_t buf_size,
                                     const char *session_id,
                                     bool cold_start_warmup,
                                     const char *trace_id,
                                     size_t *out_len);
/* 构造音频 metadata 帧；binary PCM 由传输层紧随其后发送。 */
esp_err_t cloud_protocol_build_audio(char *buf,
                                     size_t buf_size,
                                     const char *session_id,
                                     const char *turn_id,
                                     const cloud_audio_stream_config_t *cfg,
                                     size_t actual_bytes,
                                     uint32_t duration_ms,
                                     const char *trace_id,
                                     size_t *out_len);
/* 构造带 purpose 的音频 metadata；control_probe 只用于打断确认。 */
esp_err_t cloud_protocol_build_audio_with_purpose(char *buf,
                                                  size_t buf_size,
                                                  const char *session_id,
                                                  const char *turn_id,
                                                  const cloud_audio_stream_config_t *cfg,
                                                  size_t actual_bytes,
                                                  uint32_t duration_ms,
                                                  const char *purpose,
                                                  const char *trace_id,
                                                  size_t *out_len);
/* 构造流式 ASR 上行控制帧；start 后连续发送 binary PCM，end 用于关闭当前 stream。 */
esp_err_t cloud_protocol_build_audio_stream_start(char *buf,
                                                  size_t buf_size,
                                                  const char *session_id,
                                                  const char *turn_id,
                                                  const char *stream_id,
                                                  const char *trace_id,
                                                  size_t *out_len);
esp_err_t cloud_protocol_build_audio_stream_end(char *buf,
                                                size_t buf_size,
                                                const char *session_id,
                                                const char *stream_id,
                                                const char *reason,
                                                size_t *out_len);
/* 构造取消当前 turn 帧；不结束 active session。 */
esp_err_t cloud_protocol_build_cancel(char *buf,
                                      size_t buf_size,
                                      const char *session_id,
                                      const char *turn_id,
                                      const char *reason,
                                      const char *trace_id,
                                      size_t *out_len);
/* 构造结束 active session 帧。 */
esp_err_t cloud_protocol_build_end(char *buf,
                                   size_t buf_size,
                                   const char *session_id,
                                   const char *reason,
                                   const char *trace_id,
                                   size_t *out_len);

/* 解析 Cloud 下行 JSON text；audio_chunk 的 binary PCM 由上层按 bytes_len 再读取。 */
esp_err_t cloud_protocol_parse_text(const char *json, size_t len, cloud_protocol_message_t *out);

#ifdef __cplusplus
}
#endif
