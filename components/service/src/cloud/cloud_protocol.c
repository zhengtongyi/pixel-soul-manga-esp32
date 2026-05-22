#include "cloud_protocol.h"

#include <stdlib.h>
#include <string.h>

#include "cJSON.h"

static bool is_non_empty(const char *value)
{
    return value != NULL && value[0] != '\0';
}

static esp_err_t copy_string(char *dst, size_t dst_size, const char *src)
{
    size_t len;

    if (dst == NULL || dst_size == 0 || src == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    len = strlen(src);
    if (len + 1 > dst_size) {
        return ESP_ERR_INVALID_SIZE;
    }

    memcpy(dst, src, len + 1);
    return ESP_OK;
}

static esp_err_t copy_string_truncated(char *dst, size_t dst_size, const char *src)
{
    size_t len;

    if (dst == NULL || dst_size == 0 || src == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    len = strlen(src);
    if (len >= dst_size) {
        len = dst_size - 1;
    }

    memcpy(dst, src, len);
    dst[len] = '\0';
    return ESP_OK;
}

static esp_err_t validate_audio_config(const cloud_audio_stream_config_t *cfg)
{
    if (cfg == NULL || !is_non_empty(cfg->format)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (cfg->sample_rate == 0 || cfg->channels == 0 || cfg->bits_per_sample == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    if (cfg->gain_db < CLOUD_PROTOCOL_MIN_GAIN_DB ||
        cfg->gain_db > CLOUD_PROTOCOL_MAX_GAIN_DB) {
        return ESP_ERR_INVALID_ARG;
    }
    return ESP_OK;
}

void cloud_protocol_default_audio_config(cloud_audio_stream_config_t *out)
{
    if (out == NULL) {
        return;
    }

    memset(out, 0, sizeof(*out));
    (void)copy_string(out->format, sizeof(out->format), CLOUD_PROTOCOL_DEFAULT_AUDIO_FORMAT);
    out->sample_rate = CLOUD_PROTOCOL_DEFAULT_SAMPLE_RATE;
    out->channels = CLOUD_PROTOCOL_DEFAULT_CHANNELS;
    out->bits_per_sample = CLOUD_PROTOCOL_DEFAULT_BITS;
    out->gain_db = CLOUD_PROTOCOL_DEFAULT_GAIN_DB;
}

static bool add_optional_string(cJSON *root, const char *name, const char *value)
{
    if (!is_non_empty(value)) {
        return true;
    }
    return cJSON_AddStringToObject(root, name, value) != NULL;
}

static bool add_audio_config(cJSON *root, const char *name, const cloud_audio_stream_config_t *cfg)
{
    cJSON *audio = cJSON_AddObjectToObject(root, name);

    if (audio == NULL) {
        return false;
    }
    if (cJSON_AddStringToObject(audio, "format", cfg->format) == NULL) {
        return false;
    }
    if (cJSON_AddNumberToObject(audio, "sample_rate", cfg->sample_rate) == NULL) {
        return false;
    }
    if (cJSON_AddNumberToObject(audio, "channels", cfg->channels) == NULL) {
        return false;
    }
    if (cJSON_AddNumberToObject(audio, "bits_per_sample", cfg->bits_per_sample) == NULL) {
        return false;
    }
    return cJSON_AddNumberToObject(audio, "gain_db", cfg->gain_db) != NULL;
}

/* 阶段 1：所有上行 builder 统一通过 cJSON 生成 compact JSON，调用方负责提供发送缓冲。 */
static esp_err_t print_json(cJSON *root, char *buf, size_t buf_size, size_t *out_len)
{
    char *json;
    size_t len;

    if (root == NULL || buf == NULL || buf_size == 0) {
        return ESP_ERR_INVALID_ARG;
    }

    json = cJSON_PrintUnformatted(root);
    if (json == NULL) {
        return ESP_ERR_NO_MEM;
    }

    len = strlen(json);
    if (len + 1 > buf_size) {
        cJSON_free(json);
        return ESP_ERR_INVALID_SIZE;
    }

    memcpy(buf, json, len + 1);
    if (out_len != NULL) {
        *out_len = len;
    }
    cJSON_free(json);
    return ESP_OK;
}

static esp_err_t build_json(cJSON *root, char *buf, size_t buf_size, size_t *out_len)
{
    esp_err_t ret = print_json(root, buf, buf_size, out_len);

    cJSON_Delete(root);
    return ret;
}

esp_err_t cloud_protocol_build_connect(char *buf,
                                       size_t buf_size,
                                       const char *device_id,
                                       const cloud_audio_stream_config_t *input_cfg,
                                       const cloud_audio_stream_config_t *output_cfg,
                                       const char *trace_id,
                                       size_t *out_len)
{
    cJSON *root;

    if (buf == NULL || !is_non_empty(device_id) ||
        validate_audio_config(input_cfg) != ESP_OK ||
        validate_audio_config(output_cfg) != ESP_OK) {
        return ESP_ERR_INVALID_ARG;
    }

    root = cJSON_CreateObject();
    if (root == NULL) {
        return ESP_ERR_NO_MEM;
    }

    if (cJSON_AddStringToObject(root, "type", "connect") == NULL ||
        cJSON_AddStringToObject(root, "device_id", device_id) == NULL ||
        !add_audio_config(root, "input_audio_config", input_cfg) ||
        !add_audio_config(root, "output_audio_config", output_cfg) ||
        !add_optional_string(root, "trace_id", trace_id)) {
        cJSON_Delete(root);
        return ESP_ERR_NO_MEM;
    }

    return build_json(root, buf, buf_size, out_len);
}

esp_err_t cloud_protocol_build_hello(char *buf,
                                     size_t buf_size,
                                     const char *session_id,
                                     bool cold_start_warmup,
                                     const char *trace_id,
                                     size_t *out_len)
{
    cJSON *root;

    if (buf == NULL || !is_non_empty(session_id)) {
        return ESP_ERR_INVALID_ARG;
    }

    root = cJSON_CreateObject();
    if (root == NULL) {
        return ESP_ERR_NO_MEM;
    }

    if (cJSON_AddStringToObject(root, "type", "hello") == NULL ||
        cJSON_AddStringToObject(root, "session_id", session_id) == NULL ||
        cJSON_AddBoolToObject(root, "cold_start_warmup", cold_start_warmup) == NULL ||
        !add_optional_string(root, "trace_id", trace_id)) {
        cJSON_Delete(root);
        return ESP_ERR_NO_MEM;
    }

    return build_json(root, buf, buf_size, out_len);
}

esp_err_t cloud_protocol_build_audio_with_purpose(char *buf,
                                                  size_t buf_size,
                                                  const char *session_id,
                                                  const char *turn_id,
                                                  const cloud_audio_stream_config_t *cfg,
                                                  size_t actual_bytes,
                                                  uint32_t duration_ms,
                                                  const char *purpose,
                                                  const char *trace_id,
                                                  size_t *out_len)
{
    cJSON *root;

    if (buf == NULL || !is_non_empty(session_id) || !is_non_empty(turn_id) ||
        validate_audio_config(cfg) != ESP_OK) {
        return ESP_ERR_INVALID_ARG;
    }

    root = cJSON_CreateObject();
    if (root == NULL) {
        return ESP_ERR_NO_MEM;
    }

    if (cJSON_AddStringToObject(root, "type", "audio") == NULL ||
        cJSON_AddStringToObject(root, "session_id", session_id) == NULL ||
        cJSON_AddStringToObject(root, "turn_id", turn_id) == NULL ||
        cJSON_AddStringToObject(root, "audio_format", cfg->format) == NULL ||
        cJSON_AddNumberToObject(root, "sample_rate", cfg->sample_rate) == NULL ||
        cJSON_AddNumberToObject(root, "channels", cfg->channels) == NULL ||
        cJSON_AddNumberToObject(root, "bits_per_sample", cfg->bits_per_sample) == NULL ||
        cJSON_AddNumberToObject(root, "actual_bytes", (double)actual_bytes) == NULL ||
        cJSON_AddNumberToObject(root, "duration_ms", duration_ms) == NULL ||
        !add_optional_string(root, "purpose", purpose) ||
        !add_optional_string(root, "trace_id", trace_id)) {
        cJSON_Delete(root);
        return ESP_ERR_NO_MEM;
    }

    return build_json(root, buf, buf_size, out_len);
}

esp_err_t cloud_protocol_build_audio(char *buf,
                                     size_t buf_size,
                                     const char *session_id,
                                     const char *turn_id,
                                     const cloud_audio_stream_config_t *cfg,
                                     size_t actual_bytes,
                                     uint32_t duration_ms,
                                     const char *trace_id,
                                     size_t *out_len)
{
    return cloud_protocol_build_audio_with_purpose(buf,
                                                   buf_size,
                                                   session_id,
                                                   turn_id,
                                                   cfg,
                                                   actual_bytes,
                                                   duration_ms,
                                                   NULL,
                                                    trace_id,
                                                    out_len);
}

esp_err_t cloud_protocol_build_audio_stream_start(char *buf,
                                                  size_t buf_size,
                                                  const char *session_id,
                                                  const char *turn_id,
                                                  const char *stream_id,
                                                  const char *trace_id,
                                                  size_t *out_len)
{
    cJSON *root;

    if (buf == NULL || !is_non_empty(session_id) ||
        !is_non_empty(turn_id) || !is_non_empty(stream_id) ||
        !is_non_empty(trace_id)) {
        return ESP_ERR_INVALID_ARG;
    }

    root = cJSON_CreateObject();
    if (root == NULL) {
        return ESP_ERR_NO_MEM;
    }

    if (cJSON_AddStringToObject(root, "type", "audio_stream_start") == NULL ||
        cJSON_AddStringToObject(root, "session_id", session_id) == NULL ||
        cJSON_AddStringToObject(root, "turn_id", turn_id) == NULL ||
        cJSON_AddStringToObject(root, "stream_id", stream_id) == NULL ||
        cJSON_AddStringToObject(root, "trace_id", trace_id) == NULL) {
        cJSON_Delete(root);
        return ESP_ERR_NO_MEM;
    }

    return build_json(root, buf, buf_size, out_len);
}

esp_err_t cloud_protocol_build_audio_stream_end(char *buf,
                                                size_t buf_size,
                                                const char *session_id,
                                                const char *stream_id,
                                                const char *reason,
                                                size_t *out_len)
{
    cJSON *root;

    if (buf == NULL || !is_non_empty(session_id) || !is_non_empty(stream_id)) {
        return ESP_ERR_INVALID_ARG;
    }

    root = cJSON_CreateObject();
    if (root == NULL) {
        return ESP_ERR_NO_MEM;
    }

    if (cJSON_AddStringToObject(root, "type", "audio_stream_end") == NULL ||
        cJSON_AddStringToObject(root, "session_id", session_id) == NULL ||
        cJSON_AddStringToObject(root, "stream_id", stream_id) == NULL ||
        !add_optional_string(root, "reason", reason)) {
        cJSON_Delete(root);
        return ESP_ERR_NO_MEM;
    }

    return build_json(root, buf, buf_size, out_len);
}

esp_err_t cloud_protocol_build_cancel(char *buf,
                                      size_t buf_size,
                                      const char *session_id,
                                      const char *turn_id,
                                      const char *reason,
                                      const char *trace_id,
                                      size_t *out_len)
{
    cJSON *root;

    if (buf == NULL || !is_non_empty(session_id)) {
        return ESP_ERR_INVALID_ARG;
    }

    root = cJSON_CreateObject();
    if (root == NULL) {
        return ESP_ERR_NO_MEM;
    }

    if (cJSON_AddStringToObject(root, "type", "cancel") == NULL ||
        cJSON_AddStringToObject(root, "session_id", session_id) == NULL ||
        !add_optional_string(root, "turn_id", turn_id) ||
        !add_optional_string(root, "reason", reason) ||
        !add_optional_string(root, "trace_id", trace_id)) {
        cJSON_Delete(root);
        return ESP_ERR_NO_MEM;
    }

    return build_json(root, buf, buf_size, out_len);
}

esp_err_t cloud_protocol_build_end(char *buf,
                                   size_t buf_size,
                                   const char *session_id,
                                   const char *reason,
                                   const char *trace_id,
                                   size_t *out_len)
{
    cJSON *root;

    if (buf == NULL || !is_non_empty(session_id)) {
        return ESP_ERR_INVALID_ARG;
    }

    root = cJSON_CreateObject();
    if (root == NULL) {
        return ESP_ERR_NO_MEM;
    }

    if (cJSON_AddStringToObject(root, "type", "end") == NULL ||
        cJSON_AddStringToObject(root, "session_id", session_id) == NULL ||
        !add_optional_string(root, "reason", reason) ||
        !add_optional_string(root, "trace_id", trace_id)) {
        cJSON_Delete(root);
        return ESP_ERR_NO_MEM;
    }

    return build_json(root, buf, buf_size, out_len);
}

/* 阶段 2：下行 parser 只复制固定字段，未知字段不进入设备侧结构体。 */
static cJSON *get_item(const cJSON *root, const char *name)
{
    return cJSON_GetObjectItemCaseSensitive(root, name);
}

static esp_err_t get_required_string(const cJSON *root, const char *name, char *dst, size_t dst_size)
{
    cJSON *item = get_item(root, name);

    if (!cJSON_IsString(item) || !is_non_empty(item->valuestring)) {
        return ESP_ERR_INVALID_ARG;
    }
    return copy_string(dst, dst_size, item->valuestring);
}

static esp_err_t get_required_string_truncated(const cJSON *root,
                                               const char *name,
                                               char *dst,
                                               size_t dst_size)
{
    cJSON *item = get_item(root, name);

    if (!cJSON_IsString(item) || !is_non_empty(item->valuestring)) {
        return ESP_ERR_INVALID_ARG;
    }
    return copy_string_truncated(dst, dst_size, item->valuestring);
}

static esp_err_t get_optional_string(const cJSON *root, const char *name, char *dst, size_t dst_size)
{
    cJSON *item = get_item(root, name);

    if (item == NULL || cJSON_IsNull(item)) {
        return ESP_OK;
    }
    if (!cJSON_IsString(item) || !is_non_empty(item->valuestring)) {
        return ESP_ERR_INVALID_ARG;
    }
    return copy_string(dst, dst_size, item->valuestring);
}

static esp_err_t get_optional_json(const cJSON *root, const char *name, char *dst, size_t dst_size)
{
    cJSON *item = get_item(root, name);
    char *json;
    esp_err_t ret;

    if (dst == NULL || dst_size == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    if (item == NULL || cJSON_IsNull(item)) {
        return ESP_OK;
    }

    json = cJSON_PrintUnformatted(item);
    if (json == NULL) {
        return ESP_ERR_NO_MEM;
    }

    ret = copy_string(dst, dst_size, json);
    cJSON_free(json);
    return ret;
}

static esp_err_t get_optional_data_string(const cJSON *root, const char *name, char *dst, size_t dst_size)
{
    cJSON *data = get_item(root, "data");
    cJSON *item;

    if (data == NULL || cJSON_IsNull(data)) {
        return ESP_OK;
    }
    if (!cJSON_IsObject(data)) {
        return ESP_ERR_INVALID_ARG;
    }
    item = get_item(data, name);
    if (item == NULL || cJSON_IsNull(item)) {
        return ESP_OK;
    }
    if (!cJSON_IsString(item) || !is_non_empty(item->valuestring)) {
        return ESP_ERR_INVALID_ARG;
    }
    return copy_string(dst, dst_size, item->valuestring);
}

static esp_err_t get_required_bool(const cJSON *root, const char *name, bool *out)
{
    cJSON *item = get_item(root, name);

    if (!cJSON_IsBool(item) || out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    *out = cJSON_IsTrue(item);
    return ESP_OK;
}

static esp_err_t get_number(const cJSON *root,
                            const char *name,
                            bool required,
                            double max_value,
                            uint32_t *out)
{
    cJSON *item = get_item(root, name);
    double value;

    if (item == NULL || cJSON_IsNull(item)) {
        return required ? ESP_ERR_INVALID_ARG : ESP_OK;
    }
    if (!cJSON_IsNumber(item)) {
        return ESP_ERR_INVALID_ARG;
    }

    value = item->valuedouble;
    if (value < 0 || value > max_value || value != (double)((uint32_t)value)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (out != NULL) {
        *out = (uint32_t)value;
    }
    return ESP_OK;
}

static esp_err_t get_signed_number(const cJSON *root,
                                   const char *name,
                                   bool required,
                                   int32_t min_value,
                                   int32_t max_value,
                                   int32_t *out)
{
    cJSON *item = get_item(root, name);
    double value;

    if (item == NULL || cJSON_IsNull(item)) {
        return required ? ESP_ERR_INVALID_ARG : ESP_OK;
    }
    if (!cJSON_IsNumber(item)) {
        return ESP_ERR_INVALID_ARG;
    }

    value = item->valuedouble;
    if (value < (double)min_value ||
        value > (double)max_value ||
        value != (double)((int32_t)value)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (out != NULL) {
        *out = (int32_t)value;
    }
    return ESP_OK;
}

static esp_err_t get_required_size(const cJSON *root, const char *name, size_t *out)
{
    cJSON *item = get_item(root, name);
    double value;

    if (!cJSON_IsNumber(item) || out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    value = item->valuedouble;
    if (value < 0 || value > (double)SIZE_MAX || value != (double)((size_t)value)) {
        return ESP_ERR_INVALID_ARG;
    }

    *out = (size_t)value;
    return ESP_OK;
}

static esp_err_t parse_audio_config(const cJSON *root,
                                    const char *name,
                                    cloud_audio_stream_config_t *out)
{
    cJSON *audio = get_item(root, name);
    uint32_t value;
    int32_t signed_value = CLOUD_PROTOCOL_DEFAULT_GAIN_DB;
    esp_err_t ret;

    if (!cJSON_IsObject(audio) || out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    ret = get_required_string(audio, "format", out->format, sizeof(out->format));
    if (ret != ESP_OK) {
        return ret;
    }

    ret = get_number(audio, "sample_rate", true, UINT32_MAX, &out->sample_rate);
    if (ret != ESP_OK) {
        return ret;
    }

    ret = get_number(audio, "channels", true, UINT8_MAX, &value);
    if (ret != ESP_OK) {
        return ret;
    }
    out->channels = (uint8_t)value;

    ret = get_number(audio, "bits_per_sample", true, UINT8_MAX, &value);
    if (ret != ESP_OK) {
        return ret;
    }
    out->bits_per_sample = (uint8_t)value;

    ret = get_signed_number(audio,
                            "gain_db",
                            false,
                            CLOUD_PROTOCOL_MIN_GAIN_DB,
                            CLOUD_PROTOCOL_MAX_GAIN_DB,
                            &signed_value);
    if (ret != ESP_OK) {
        return ret;
    }
    out->gain_db = (int8_t)signed_value;

    return validate_audio_config(out);
}

/* connect_ack 绑定本连接实际音频能力，后续 ws_client 可据此校验本地配置。 */
static esp_err_t parse_connect_ack(const cJSON *root, cloud_protocol_message_t *out)
{
    esp_err_t ret;

    ret = get_required_string(root, "device_id", out->device_id, sizeof(out->device_id));
    if (ret != ESP_OK) {
        return ret;
    }
    ret = get_required_bool(root, "accepted", &out->accepted);
    if (ret != ESP_OK) {
        return ret;
    }
    ret = parse_audio_config(root, "input_audio_config", &out->input_audio_config);
    if (ret != ESP_OK) {
        return ret;
    }
    return parse_audio_config(root, "output_audio_config", &out->output_audio_config);
}

static esp_err_t parse_hello_ack(const cJSON *root, cloud_protocol_message_t *out)
{
    esp_err_t ret;

    ret = get_optional_string(root, "device_id", out->device_id, sizeof(out->device_id));
    if (ret != ESP_OK) {
        return ret;
    }
    ret = get_required_bool(root, "started", &out->started);
    if (ret != ESP_OK) {
        return ret;
    }
    return get_required_string(root, "session_id", out->session_id, sizeof(out->session_id));
}

/* event 只承载会话/turn/控制类事件；data 仍留给后续业务层按需扩展。 */
static esp_err_t parse_event(const cJSON *root, cloud_protocol_message_t *out)
{
    esp_err_t ret;

    ret = get_optional_string(root, "device_id", out->device_id, sizeof(out->device_id));
    if (ret != ESP_OK) {
        return ret;
    }
    ret = get_required_string(root, "event", out->event, sizeof(out->event));
    if (ret != ESP_OK) {
        return ret;
    }
    ret = get_optional_string(root, "session_id", out->session_id, sizeof(out->session_id));
    if (ret != ESP_OK) {
        return ret;
    }
    ret = get_optional_string(root, "turn_id", out->turn_id, sizeof(out->turn_id));
    if (ret != ESP_OK) {
        return ret;
    }
    ret = get_optional_string(root, "stream_id", out->stream_id, sizeof(out->stream_id));
    if (ret != ESP_OK) {
        return ret;
    }
    ret = get_optional_string(root, "text", out->text, sizeof(out->text));
    if (ret != ESP_OK) {
        return ret;
    }
    if (out->text[0] == '\0') {
        ret = get_optional_data_string(root, "text", out->text, sizeof(out->text));
        if (ret != ESP_OK) {
            return ret;
        }
    }
    ret = get_optional_string(root, "reason", out->reason, sizeof(out->reason));
    if (ret != ESP_OK) {
        return ret;
    }
    if (out->reason[0] == '\0') {
        ret = get_optional_data_string(root, "reason", out->reason, sizeof(out->reason));
        if (ret != ESP_OK) {
            return ret;
        }
    }
    return get_optional_json(root, "data", out->data_json, sizeof(out->data_json));
}

/* audio_chunk 只解析 metadata；下一帧 binary 长度由 bytes_len 交给传输层校验。 */
static esp_err_t parse_audio_chunk(const cJSON *root, cloud_protocol_message_t *out)
{
    uint32_t value;
    esp_err_t ret;

    ret = get_optional_string(root, "device_id", out->device_id, sizeof(out->device_id));
    if (ret != ESP_OK) {
        return ret;
    }
    ret = get_required_string(root, "session_id", out->session_id, sizeof(out->session_id));
    if (ret != ESP_OK) {
        return ret;
    }
    ret = get_optional_string(root, "turn_id", out->turn_id, sizeof(out->turn_id));
    if (ret != ESP_OK) {
        return ret;
    }
    ret = get_optional_string(root, "stream_id", out->stream_id, sizeof(out->stream_id));
    if (ret != ESP_OK) {
        return ret;
    }
    ret = get_required_string(root, "kind", out->kind, sizeof(out->kind));
    if (ret != ESP_OK) {
        return ret;
    }
    ret = get_required_string_truncated(root, "text", out->text, sizeof(out->text));
    if (ret != ESP_OK) {
        return ret;
    }
    ret = get_number(root, "chunk_index", true, INT32_MAX, &value);
    if (ret != ESP_OK) {
        return ret;
    }
    out->chunk_index = (int32_t)value;

    ret = get_required_string(root, "audio_format", out->audio_config.format, sizeof(out->audio_config.format));
    if (ret != ESP_OK) {
        return ret;
    }
    ret = get_number(root, "sample_rate", true, UINT32_MAX, &out->audio_config.sample_rate);
    if (ret != ESP_OK) {
        return ret;
    }
    ret = get_number(root, "channels", true, UINT8_MAX, &value);
    if (ret != ESP_OK) {
        return ret;
    }
    out->audio_config.channels = (uint8_t)value;

    ret = get_number(root, "bits_per_sample", true, UINT8_MAX, &value);
    if (ret != ESP_OK) {
        return ret;
    }
    out->audio_config.bits_per_sample = (uint8_t)value;

    ret = get_number(root, "duration_ms", false, UINT32_MAX, &out->duration_ms);
    if (ret != ESP_OK) {
        return ret;
    }
    return get_required_size(root, "bytes_len", &out->bytes_len);
}

/* error 只暴露 Cloud 对设备公开的错误码和消息，不解析内部 provider 字段。 */
static esp_err_t parse_error(const cJSON *root, cloud_protocol_message_t *out)
{
    esp_err_t ret;

    ret = get_optional_string(root, "device_id", out->device_id, sizeof(out->device_id));
    if (ret != ESP_OK) {
        return ret;
    }
    ret = get_required_string(root, "code", out->code, sizeof(out->code));
    if (ret != ESP_OK) {
        return ret;
    }
    ret = get_required_string(root, "message", out->message, sizeof(out->message));
    if (ret != ESP_OK) {
        return ret;
    }
    ret = get_optional_string(root, "session_id", out->session_id, sizeof(out->session_id));
    if (ret != ESP_OK) {
        return ret;
    }
    return get_optional_string(root, "turn_id", out->turn_id, sizeof(out->turn_id));
}

static esp_err_t parse_disconnect(const cJSON *root, cloud_protocol_message_t *out)
{
    esp_err_t ret;

    ret = get_optional_string(root, "device_id", out->device_id, sizeof(out->device_id));
    if (ret != ESP_OK) {
        return ret;
    }
    ret = get_required_string(root, "reason", out->reason, sizeof(out->reason));
    if (ret != ESP_OK) {
        return ret;
    }
    return get_optional_string(root, "session_id", out->session_id, sizeof(out->session_id));
}

static cloud_protocol_message_type_t message_type_from_string(const char *type)
{
    if (strcmp(type, "connect_ack") == 0) {
        return CLOUD_PROTOCOL_MSG_CONNECT_ACK;
    }
    if (strcmp(type, "hello_ack") == 0) {
        return CLOUD_PROTOCOL_MSG_HELLO_ACK;
    }
    if (strcmp(type, "event") == 0) {
        return CLOUD_PROTOCOL_MSG_EVENT;
    }
    if (strcmp(type, "audio_chunk") == 0) {
        return CLOUD_PROTOCOL_MSG_AUDIO_CHUNK;
    }
    if (strcmp(type, "error") == 0) {
        return CLOUD_PROTOCOL_MSG_ERROR;
    }
    if (strcmp(type, "disconnect") == 0) {
        return CLOUD_PROTOCOL_MSG_DISCONNECT;
    }
    return CLOUD_PROTOCOL_MSG_UNKNOWN;
}

static esp_err_t parse_known_message(const cJSON *root, cloud_protocol_message_t *out)
{
    switch (out->type) {
    case CLOUD_PROTOCOL_MSG_CONNECT_ACK:
        return parse_connect_ack(root, out);
    case CLOUD_PROTOCOL_MSG_HELLO_ACK:
        return parse_hello_ack(root, out);
    case CLOUD_PROTOCOL_MSG_EVENT:
        return parse_event(root, out);
    case CLOUD_PROTOCOL_MSG_AUDIO_CHUNK:
        return parse_audio_chunk(root, out);
    case CLOUD_PROTOCOL_MSG_ERROR:
        return parse_error(root, out);
    case CLOUD_PROTOCOL_MSG_DISCONNECT:
        return parse_disconnect(root, out);
    case CLOUD_PROTOCOL_MSG_UNKNOWN:
    default:
        return ESP_OK;
    }
}

esp_err_t cloud_protocol_parse_text(const char *json, size_t len, cloud_protocol_message_t *out)
{
    char *text;
    cJSON *root;
    esp_err_t ret;

    if (json == NULL || len == 0 || out == NULL || memchr(json, '\0', len) != NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    text = (char *)malloc(len + 1);
    if (text == NULL) {
        return ESP_ERR_NO_MEM;
    }
    memcpy(text, json, len);
    text[len] = '\0';

    root = cJSON_Parse(text);
    free(text);
    if (!cJSON_IsObject(root)) {
        cJSON_Delete(root);
        return ESP_ERR_INVALID_ARG;
    }

    memset(out, 0, sizeof(*out));

    ret = get_required_string(root, "type", out->raw_type, sizeof(out->raw_type));
    if (ret != ESP_OK) {
        cJSON_Delete(root);
        return ret;
    }
    ret = get_optional_string(root, "trace_id", out->trace_id, sizeof(out->trace_id));
    if (ret != ESP_OK) {
        cJSON_Delete(root);
        return ret;
    }

    out->type = message_type_from_string(out->raw_type);
    ret = parse_known_message(root, out);
    cJSON_Delete(root);
    return ret;
}
