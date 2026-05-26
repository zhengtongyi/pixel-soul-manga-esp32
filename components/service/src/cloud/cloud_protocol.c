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

static esp_err_t validate_audio_config(const cloud_audio_stream_config_t *cfg)
{
    if (cfg == NULL ||
        !is_non_empty(cfg->media_type) ||
        !is_non_empty(cfg->format)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (strcmp(cfg->media_type, CLOUD_PROTOCOL_DEFAULT_MEDIA_TYPE) != 0) {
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
    (void)copy_string(out->media_type, sizeof(out->media_type), CLOUD_PROTOCOL_DEFAULT_MEDIA_TYPE);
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

static bool add_media_config(cJSON *root, const char *name, const cloud_audio_stream_config_t *cfg)
{
    cJSON *audio = cJSON_AddObjectToObject(root, name);

    if (audio == NULL) {
        return false;
    }
    if (cJSON_AddStringToObject(audio, "media_type", cfg->media_type) == NULL) {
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
    return cJSON_AddNumberToObject(audio, "bits_per_sample", cfg->bits_per_sample) != NULL;
}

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

esp_err_t cloud_protocol_build_session_start(char *buf,
                                             size_t buf_size,
                                             const char *client_id,
                                             const cloud_audio_stream_config_t *input_cfg,
                                             const cloud_audio_stream_config_t *output_cfg,
                                             const char *trace_id,
                                             size_t *out_len)
{
    cJSON *root;

    if (buf == NULL || !is_non_empty(client_id) ||
        validate_audio_config(input_cfg) != ESP_OK ||
        validate_audio_config(output_cfg) != ESP_OK) {
        return ESP_ERR_INVALID_ARG;
    }

    root = cJSON_CreateObject();
    if (root == NULL) {
        return ESP_ERR_NO_MEM;
    }

    if (cJSON_AddStringToObject(root, "type", "session_start") == NULL ||
        cJSON_AddStringToObject(root, "protocol_version", CLOUD_PROTOCOL_VERSION) == NULL ||
        cJSON_AddStringToObject(root, "client_id", client_id) == NULL ||
        !add_media_config(root, "input_media_config", input_cfg) ||
        !add_media_config(root, "output_media_config", output_cfg) ||
        !add_optional_string(root, "trace_id", trace_id)) {
        cJSON_Delete(root);
        return ESP_ERR_NO_MEM;
    }

    return build_json(root, buf, buf_size, out_len);
}

esp_err_t cloud_protocol_build_wake_start(char *buf,
                                          size_t buf_size,
                                          const char *session_id,
                                          const char *reason,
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

    if (cJSON_AddStringToObject(root, "type", "wake_start") == NULL ||
        cJSON_AddStringToObject(root, "session_id", session_id) == NULL ||
        cJSON_AddBoolToObject(root, "cold_start_warmup", cold_start_warmup) == NULL ||
        !add_optional_string(root, "reason", reason) ||
        !add_optional_string(root, "trace_id", trace_id)) {
        cJSON_Delete(root);
        return ESP_ERR_NO_MEM;
    }

    return build_json(root, buf, buf_size, out_len);
}

esp_err_t cloud_protocol_build_session_close(char *buf,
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

    if (cJSON_AddStringToObject(root, "type", "session_close") == NULL ||
        cJSON_AddStringToObject(root, "session_id", session_id) == NULL ||
        !add_optional_string(root, "reason", reason) ||
        !add_optional_string(root, "trace_id", trace_id)) {
        cJSON_Delete(root);
        return ESP_ERR_NO_MEM;
    }

    return build_json(root, buf, buf_size, out_len);
}

esp_err_t cloud_protocol_build_error(char *buf,
                                     size_t buf_size,
                                     const char *code,
                                     const char *message,
                                     bool retryable,
                                     const char *scope,
                                     const char *session_id,
                                     const char *turn_id,
                                     const char *trace_id,
                                     size_t *out_len)
{
    cJSON *root;

    if (buf == NULL ||
        !is_non_empty(code) ||
        !is_non_empty(message) ||
        !is_non_empty(scope)) {
        return ESP_ERR_INVALID_ARG;
    }

    root = cJSON_CreateObject();
    if (root == NULL) {
        return ESP_ERR_NO_MEM;
    }

    if (cJSON_AddStringToObject(root, "type", "error") == NULL ||
        cJSON_AddStringToObject(root, "code", code) == NULL ||
        cJSON_AddStringToObject(root, "message", message) == NULL ||
        cJSON_AddBoolToObject(root, "retryable", retryable) == NULL ||
        cJSON_AddStringToObject(root, "scope", scope) == NULL ||
        !add_optional_string(root, "session_id", session_id) ||
        !add_optional_string(root, "turn_id", turn_id) ||
        !add_optional_string(root, "trace_id", trace_id)) {
        cJSON_Delete(root);
        return ESP_ERR_NO_MEM;
    }

    return build_json(root, buf, buf_size, out_len);
}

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

static esp_err_t get_optional_string_allow_empty(const cJSON *root,
                                                const char *name,
                                                char *dst,
                                                size_t dst_size)
{
    cJSON *item = get_item(root, name);

    if (dst == NULL || dst_size == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    if (item == NULL || cJSON_IsNull(item)) {
        return ESP_OK;
    }
    if (!cJSON_IsString(item)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (item->valuestring == NULL || item->valuestring[0] == '\0') {
        dst[0] = '\0';
        return ESP_OK;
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

static esp_err_t parse_media_config(const cJSON *root,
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

    memset(out, 0, sizeof(*out));
    ret = get_required_string(audio, "media_type", out->media_type, sizeof(out->media_type));
    if (ret != ESP_OK) {
        return ret;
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

static esp_err_t parse_session_start_ack(const cJSON *root, cloud_protocol_message_t *out)
{
    esp_err_t ret;

    ret = get_required_bool(root, "accepted", &out->accepted);
    if (ret != ESP_OK) {
        return ret;
    }
    ret = get_optional_string(root, "client_id", out->client_id, sizeof(out->client_id));
    if (ret != ESP_OK) {
        return ret;
    }
    if (out->client_id[0] != '\0') {
        ret = copy_string(out->device_id, sizeof(out->device_id), out->client_id);
        if (ret != ESP_OK) {
            return ret;
        }
    }
    ret = get_required_string(root, "session_id", out->session_id, sizeof(out->session_id));
    if (ret != ESP_OK) {
        return ret;
    }
    ret = parse_media_config(root, "input_media_config", &out->input_audio_config);
    if (ret != ESP_OK) {
        return ret;
    }
    return parse_media_config(root, "output_media_config", &out->output_audio_config);
}

static esp_err_t parse_turn_new(const cJSON *root, cloud_protocol_message_t *out)
{
    esp_err_t ret;

    ret = get_required_string(root, "session_id", out->session_id, sizeof(out->session_id));
    if (ret != ESP_OK) {
        return ret;
    }
    ret = get_required_string(root, "turn_id", out->turn_id, sizeof(out->turn_id));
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
    return get_optional_json(root, "data", out->data_json, sizeof(out->data_json));
}

static esp_err_t parse_output_text(const cJSON *root, cloud_protocol_message_t *out)
{
    esp_err_t ret;

    ret = get_required_string(root, "session_id", out->session_id, sizeof(out->session_id));
    if (ret != ESP_OK) {
        return ret;
    }
    ret = get_required_string(root, "turn_id", out->turn_id, sizeof(out->turn_id));
    if (ret != ESP_OK) {
        return ret;
    }
    ret = get_required_string(root, "text", out->text, sizeof(out->text));
    if (ret != ESP_OK) {
        return ret;
    }
    return get_number(root, "chunk_index", false, UINT32_MAX, &out->chunk_index);
}

static esp_err_t parse_turn_done(const cJSON *root, cloud_protocol_message_t *out)
{
    esp_err_t ret;

    ret = get_required_string(root, "session_id", out->session_id, sizeof(out->session_id));
    if (ret != ESP_OK) {
        return ret;
    }
    return get_required_string(root, "turn_id", out->turn_id, sizeof(out->turn_id));
}

static esp_err_t parse_session_close(const cJSON *root, cloud_protocol_message_t *out)
{
    esp_err_t ret;

    ret = get_optional_string_allow_empty(root, "session_id", out->session_id, sizeof(out->session_id));
    if (ret != ESP_OK) {
        return ret;
    }
    return get_optional_string_allow_empty(root, "reason", out->reason, sizeof(out->reason));
}

static esp_err_t parse_error(const cJSON *root, cloud_protocol_message_t *out)
{
    esp_err_t ret;

    ret = get_required_string(root, "code", out->code, sizeof(out->code));
    if (ret != ESP_OK) {
        return ret;
    }
    ret = get_required_string(root, "message", out->message, sizeof(out->message));
    if (ret != ESP_OK) {
        return ret;
    }
    ret = get_required_bool(root, "retryable", &out->retryable);
    if (ret != ESP_OK) {
        return ret;
    }
    ret = get_required_string(root, "scope", out->scope, sizeof(out->scope));
    if (ret != ESP_OK) {
        return ret;
    }
    ret = get_optional_string(root, "session_id", out->session_id, sizeof(out->session_id));
    if (ret != ESP_OK) {
        return ret;
    }
    return get_optional_string(root, "turn_id", out->turn_id, sizeof(out->turn_id));
}

static cloud_protocol_message_type_t message_type_from_string(const char *type)
{
    if (strcmp(type, "session_start_ack") == 0) {
        return CLOUD_PROTOCOL_MSG_SESSION_START_ACK;
    }
    if (strcmp(type, "turn_new") == 0) {
        return CLOUD_PROTOCOL_MSG_TURN_NEW;
    }
    if (strcmp(type, "output_text") == 0) {
        return CLOUD_PROTOCOL_MSG_OUTPUT_TEXT;
    }
    if (strcmp(type, "turn_done") == 0) {
        return CLOUD_PROTOCOL_MSG_TURN_DONE;
    }
    if (strcmp(type, "session_close") == 0) {
        return CLOUD_PROTOCOL_MSG_SESSION_CLOSE;
    }
    if (strcmp(type, "error") == 0) {
        return CLOUD_PROTOCOL_MSG_ERROR;
    }
    return CLOUD_PROTOCOL_MSG_UNKNOWN;
}

static esp_err_t parse_known_message(const cJSON *root, cloud_protocol_message_t *out)
{
    switch (out->type) {
    case CLOUD_PROTOCOL_MSG_SESSION_START_ACK:
        return parse_session_start_ack(root, out);
    case CLOUD_PROTOCOL_MSG_TURN_NEW:
        return parse_turn_new(root, out);
    case CLOUD_PROTOCOL_MSG_OUTPUT_TEXT:
        return parse_output_text(root, out);
    case CLOUD_PROTOCOL_MSG_TURN_DONE:
        return parse_turn_done(root, out);
    case CLOUD_PROTOCOL_MSG_SESSION_CLOSE:
        return parse_session_close(root, out);
    case CLOUD_PROTOCOL_MSG_ERROR:
        return parse_error(root, out);
    case CLOUD_PROTOCOL_MSG_UNKNOWN:
    default:
        return ESP_ERR_INVALID_RESPONSE;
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
