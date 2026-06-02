#include "protocol.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"

#define PROTOCOL_MEDIA_TYPE "audio"
#define PROTOCOL_FORMAT     "pcm_s16le"
#define PROTOCOL_RATE       16000
#define PROTOCOL_CHANNELS   1
#define PROTOCOL_BITS       16

static esp_err_t add_fixed_media_config(cJSON *root, const char *name);
static esp_err_t copy_printed_json(cJSON *root, char *out, size_t out_size, size_t *out_len);
static void fill_protocol_error(protocol_error_t *error, const char *code, const char *message, bool retryable, const char *scope);
static bool copy_json_string(cJSON *root, const char *name, char *out, size_t out_size, bool required, protocol_error_t *error);
static bool read_json_int(cJSON *root, const char *name, int *out, bool required, protocol_error_t *error);
static bool read_json_bool(cJSON *root, const char *name, bool *out, bool required, protocol_error_t *error);
static bool read_json_media_config(cJSON *root, const char *name, protocol_media_config_t *out, bool required, protocol_error_t *error);
static bool media_config_is_fixed(const protocol_media_config_t *media);
static protocol_msg_type_t msg_type_from_string(const char *type);
static esp_err_t parse_message_by_type(cJSON *root, protocol_message_t *out, protocol_error_t *error);

esp_err_t protocol_build_session_start(const char *client_id, const char *trace_id, char *out, size_t out_size, size_t *out_len)
{
    if (client_id == NULL || out == NULL || out_size == 0 || out_len == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    cJSON *root = cJSON_CreateObject();
    if (root == NULL) {
        return ESP_ERR_NO_MEM;
    }

    esp_err_t ret = ESP_OK;
    if (!cJSON_AddStringToObject(root, "type", "session_start") || !cJSON_AddStringToObject(root, "protocol_version", PROTOCOL_VERSION) ||
        !cJSON_AddStringToObject(root, "client_id", client_id)) {
        ret = ESP_ERR_NO_MEM;
    }
    if (ret == ESP_OK && trace_id != NULL && trace_id[0] != '\0' && !cJSON_AddStringToObject(root, "trace_id", trace_id)) {
        ret = ESP_ERR_NO_MEM;
    }
    if (ret == ESP_OK) {
        ret = add_fixed_media_config(root, "input_media_config");
    }
    if (ret == ESP_OK) {
        ret = add_fixed_media_config(root, "output_media_config");
    }
    if (ret == ESP_OK) {
        ret = copy_printed_json(root, out, out_size, out_len);
    }
    cJSON_Delete(root);
    return ret;
}

esp_err_t protocol_build_wake_start(const char *session_id,
                                    const char *trace_id,
                                    const char *reason,
                                    bool cold_start_warmup,
                                    char *out,
                                    size_t out_size,
                                    size_t *out_len)
{
    if (session_id == NULL || out == NULL || out_size == 0 || out_len == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    cJSON *root = cJSON_CreateObject();
    if (root == NULL) {
        return ESP_ERR_NO_MEM;
    }

    esp_err_t ret = ESP_OK;
    if (!cJSON_AddStringToObject(root, "type", "wake_start") || !cJSON_AddStringToObject(root, "session_id", session_id) ||
        !cJSON_AddBoolToObject(root, "cold_start_warmup", cold_start_warmup)) {
        ret = ESP_ERR_NO_MEM;
    }
    if (ret == ESP_OK && trace_id != NULL && trace_id[0] != '\0' && !cJSON_AddStringToObject(root, "trace_id", trace_id)) {
        ret = ESP_ERR_NO_MEM;
    }
    if (ret == ESP_OK && reason != NULL && reason[0] != '\0' && !cJSON_AddStringToObject(root, "reason", reason)) {
        ret = ESP_ERR_NO_MEM;
    }
    if (ret == ESP_OK) {
        ret = copy_printed_json(root, out, out_size, out_len);
    }
    cJSON_Delete(root);
    return ret;
}

esp_err_t protocol_build_session_close(const char *session_id,
                                       const char *trace_id,
                                       const char *reason,
                                       char *out,
                                       size_t out_size,
                                       size_t *out_len)
{
    if (session_id == NULL || reason == NULL || out == NULL || out_size == 0 || out_len == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    cJSON *root = cJSON_CreateObject();
    if (root == NULL) {
        return ESP_ERR_NO_MEM;
    }

    esp_err_t ret = ESP_OK;
    if (!cJSON_AddStringToObject(root, "type", "session_close") || !cJSON_AddStringToObject(root, "session_id", session_id) ||
        !cJSON_AddStringToObject(root, "reason", reason)) {
        ret = ESP_ERR_NO_MEM;
    }
    if (ret == ESP_OK && trace_id != NULL && trace_id[0] != '\0' && !cJSON_AddStringToObject(root, "trace_id", trace_id)) {
        ret = ESP_ERR_NO_MEM;
    }
    if (ret == ESP_OK) {
        ret = copy_printed_json(root, out, out_size, out_len);
    }
    cJSON_Delete(root);
    return ret;
}

esp_err_t protocol_build_turn_terminate(const char *session_id,
                                        const char *turn_id,
                                        const char *trace_id,
                                        const char *reason,
                                        char *out,
                                        size_t out_size,
                                        size_t *out_len)
{
    if (session_id == NULL || turn_id == NULL || reason == NULL || out == NULL || out_size == 0 || out_len == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    cJSON *root = cJSON_CreateObject();
    if (root == NULL) {
        return ESP_ERR_NO_MEM;
    }

    esp_err_t ret = ESP_OK;
    if (!cJSON_AddStringToObject(root, "type", "turn_terminate") ||
        !cJSON_AddStringToObject(root, "session_id", session_id) ||
        !cJSON_AddStringToObject(root, "turn_id", turn_id) ||
        !cJSON_AddStringToObject(root, "reason", reason)) {
        ret = ESP_ERR_NO_MEM;
    }
    if (ret == ESP_OK && trace_id != NULL && trace_id[0] != '\0' && !cJSON_AddStringToObject(root, "trace_id", trace_id)) {
        ret = ESP_ERR_NO_MEM;
    }
    if (ret == ESP_OK) {
        ret = copy_printed_json(root, out, out_size, out_len);
    }
    cJSON_Delete(root);
    return ret;
}

esp_err_t protocol_build_error(const protocol_error_t *error,
                               const char *session_id,
                               const char *turn_id,
                               const char *trace_id,
                               char *out,
                               size_t out_size,
                               size_t *out_len)
{
    if (error == NULL || error->code[0] == '\0' || error->message[0] == '\0' || error->scope[0] == '\0' || out == NULL || out_size == 0 ||
        out_len == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    cJSON *root = cJSON_CreateObject();
    if (root == NULL) {
        return ESP_ERR_NO_MEM;
    }

    esp_err_t ret = ESP_OK;
    if (!cJSON_AddStringToObject(root, "type", "error") || !cJSON_AddStringToObject(root, "code", error->code) ||
        !cJSON_AddStringToObject(root, "message", error->message) || !cJSON_AddBoolToObject(root, "retryable", error->retryable) ||
        !cJSON_AddStringToObject(root, "scope", error->scope)) {
        ret = ESP_ERR_NO_MEM;
    }
    if (ret == ESP_OK && session_id != NULL && session_id[0] != '\0' && !cJSON_AddStringToObject(root, "session_id", session_id)) {
        ret = ESP_ERR_NO_MEM;
    }
    if (ret == ESP_OK && turn_id != NULL && turn_id[0] != '\0' && !cJSON_AddStringToObject(root, "turn_id", turn_id)) {
        ret = ESP_ERR_NO_MEM;
    }
    if (ret == ESP_OK && trace_id != NULL && trace_id[0] != '\0' && !cJSON_AddStringToObject(root, "trace_id", trace_id)) {
        ret = ESP_ERR_NO_MEM;
    }
    if (ret == ESP_OK) {
        ret = copy_printed_json(root, out, out_size, out_len);
    }
    cJSON_Delete(root);
    return ret;
}

esp_err_t protocol_parse_text(const char *json, size_t len, protocol_message_t *out, protocol_error_t *error)
{
    if (json == NULL || len == 0 || out == NULL || error == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    memset(out, 0, sizeof(*out));
    memset(error, 0, sizeof(*error));

    cJSON *root = cJSON_ParseWithLength(json, len);
    if (!cJSON_IsObject(root)) {
        cJSON_Delete(root);
        fill_protocol_error(error, "invalid_json", "text frame is not a JSON object", false, "connection");
        return ESP_FAIL;
    }

    cJSON *type = cJSON_GetObjectItem(root, "type");
    if (!cJSON_IsString(type)) {
        cJSON_Delete(root);
        fill_protocol_error(error, "invalid_message", "missing message type", false, "connection");
        return ESP_FAIL;
    }

    out->type = msg_type_from_string(type->valuestring);
    if (out->type == PROTOCOL_MSG_UNKNOWN ||
        out->type == PROTOCOL_MSG_SESSION_START ||
        out->type == PROTOCOL_MSG_WAKE_START ||
        out->type == PROTOCOL_MSG_TURN_TERMINATE) {
        cJSON_Delete(root);
        fill_protocol_error(error, "unsupported_message_type", "unsupported message type", false, "connection");
        return ESP_FAIL;
    }

    esp_err_t ret = parse_message_by_type(root, out, error);
    cJSON_Delete(root);
    return ret;
}

static esp_err_t add_fixed_media_config(cJSON *root, const char *name)
{
    cJSON *media = cJSON_CreateObject();
    if (media == NULL) {
        return ESP_ERR_NO_MEM;
    }
    if (!cJSON_AddStringToObject(media, "media_type", PROTOCOL_MEDIA_TYPE) || !cJSON_AddStringToObject(media, "format", PROTOCOL_FORMAT) ||
        !cJSON_AddNumberToObject(media, "sample_rate", PROTOCOL_RATE) || !cJSON_AddNumberToObject(media, "channels", PROTOCOL_CHANNELS) ||
        !cJSON_AddNumberToObject(media, "bits_per_sample", PROTOCOL_BITS)) {
        cJSON_Delete(media);
        return ESP_ERR_NO_MEM;
    }
    cJSON_AddItemToObject(root, name, media);
    return ESP_OK;
}

static esp_err_t copy_printed_json(cJSON *root, char *out, size_t out_size, size_t *out_len)
{
    char *printed = cJSON_PrintUnformatted(root);
    if (printed == NULL) {
        return ESP_ERR_NO_MEM;
    }

    size_t len = strlen(printed);
    if (len + 1 > out_size) {
        free(printed);
        return ESP_ERR_INVALID_SIZE;
    }

    memcpy(out, printed, len + 1);
    *out_len = len;
    free(printed);
    return ESP_OK;
}

static void fill_protocol_error(protocol_error_t *error, const char *code, const char *message, bool retryable, const char *scope)
{
    if (error == NULL) {
        return;
    }
    snprintf(error->code, sizeof(error->code), "%s", code);
    snprintf(error->message, sizeof(error->message), "%s", message);
    error->retryable = retryable;
    snprintf(error->scope, sizeof(error->scope), "%s", scope);
}

static bool copy_json_string(cJSON *root, const char *name, char *out, size_t out_size, bool required, protocol_error_t *error)
{
    cJSON *item = cJSON_GetObjectItem(root, name);
    if (item == NULL && !required) {
        return true;
    }
    if (!cJSON_IsString(item) || item->valuestring == NULL) {
        fill_protocol_error(error, "invalid_message", "missing or invalid string field", false, "session");
        return false;
    }
    size_t len = strlen(item->valuestring);
    if (len >= out_size) {
        fill_protocol_error(error, "invalid_message", "string field is too long", false, "session");
        return false;
    }
    memcpy(out, item->valuestring, len + 1);
    return true;
}

static bool read_json_int(cJSON *root, const char *name, int *out, bool required, protocol_error_t *error)
{
    cJSON *item = cJSON_GetObjectItem(root, name);
    if (item == NULL && !required) {
        return true;
    }
    if (!cJSON_IsNumber(item)) {
        fill_protocol_error(error, "invalid_message", "missing or invalid integer field", false, "session");
        return false;
    }
    *out = item->valueint;
    return true;
}

static bool read_json_bool(cJSON *root, const char *name, bool *out, bool required, protocol_error_t *error)
{
    cJSON *item = cJSON_GetObjectItem(root, name);
    if (item == NULL && !required) {
        return true;
    }
    if (!cJSON_IsBool(item)) {
        fill_protocol_error(error, "invalid_message", "missing or invalid bool field", false, "session");
        return false;
    }
    *out = cJSON_IsTrue(item);
    return true;
}

static bool read_json_media_config(cJSON *root, const char *name, protocol_media_config_t *out, bool required, protocol_error_t *error)
{
    cJSON *media = cJSON_GetObjectItem(root, name);
    if (media == NULL && !required) {
        return true;
    }
    if (!cJSON_IsObject(media)) {
        fill_protocol_error(error, "invalid_media_config", "missing media config", false, "connection");
        return false;
    }

    if (!copy_json_string(media, "media_type", out->media_type, sizeof(out->media_type), true, error) ||
        !copy_json_string(media, "format", out->format, sizeof(out->format), true, error) ||
        !read_json_int(media, "sample_rate", &out->sample_rate, true, error) ||
        !read_json_int(media, "channels", &out->channels, true, error) ||
        !read_json_int(media, "bits_per_sample", &out->bits_per_sample, true, error)) {
        return false;
    }
    if (!media_config_is_fixed(out)) {
        fill_protocol_error(error, "invalid_media_config", "media config does not match fixed profile", false, "connection");
        return false;
    }
    return true;
}

static bool media_config_is_fixed(const protocol_media_config_t *media)
{
    return strcmp(media->media_type, PROTOCOL_MEDIA_TYPE) == 0 && strcmp(media->format, PROTOCOL_FORMAT) == 0 &&
           media->sample_rate == PROTOCOL_RATE && media->channels == PROTOCOL_CHANNELS && media->bits_per_sample == PROTOCOL_BITS;
}

static protocol_msg_type_t msg_type_from_string(const char *type)
{
    if (strcmp(type, "session_start") == 0) {
        return PROTOCOL_MSG_SESSION_START;
    }
    if (strcmp(type, "session_start_ack") == 0) {
        return PROTOCOL_MSG_SESSION_START_ACK;
    }
    if (strcmp(type, "wake_start") == 0) {
        return PROTOCOL_MSG_WAKE_START;
    }
    if (strcmp(type, "turn_new") == 0) {
        return PROTOCOL_MSG_TURN_NEW;
    }
    if (strcmp(type, "output_text") == 0) {
        return PROTOCOL_MSG_OUTPUT_TEXT;
    }
    if (strcmp(type, "turn_done") == 0) {
        return PROTOCOL_MSG_TURN_DONE;
    }
    if (strcmp(type, "session_close") == 0) {
        return PROTOCOL_MSG_SESSION_CLOSE;
    }
    if (strcmp(type, "error") == 0) {
        return PROTOCOL_MSG_ERROR;
    }
    if (strcmp(type, "turn_terminate") == 0) {
        return PROTOCOL_MSG_TURN_TERMINATE;
    }
    if (strcmp(type, "turn_terminate_ack") == 0) {
        return PROTOCOL_MSG_TURN_TERMINATE_ACK;
    }
    return PROTOCOL_MSG_UNKNOWN;
}

static esp_err_t parse_message_by_type(cJSON *root, protocol_message_t *out, protocol_error_t *error)
{
    switch (out->type) {
    case PROTOCOL_MSG_SESSION_START_ACK:
        if (!read_json_bool(root, "accepted", &out->accepted, true, error) ||
            !copy_json_string(root, "client_id", out->client_id, sizeof(out->client_id), false, error) ||
            !copy_json_string(root, "session_id", out->session_id, sizeof(out->session_id), true, error) ||
            !copy_json_string(root, "trace_id", out->trace_id, sizeof(out->trace_id), false, error) ||
            !read_json_media_config(root, "input_media_config", &out->input_media_config, true, error) ||
            !read_json_media_config(root, "output_media_config", &out->output_media_config, true, error)) {
            return ESP_FAIL;
        }
        return ESP_OK;

    case PROTOCOL_MSG_TURN_NEW: {
        cJSON *data = cJSON_GetObjectItem(root, "data");
        if (!copy_json_string(root, "session_id", out->session_id, sizeof(out->session_id), true, error) ||
            !copy_json_string(root, "turn_id", out->turn_id, sizeof(out->turn_id), true, error) ||
            !copy_json_string(root, "trace_id", out->trace_id, sizeof(out->trace_id), false, error)) {
            return ESP_FAIL;
        }
        if (!cJSON_IsObject(data)) {
            fill_protocol_error(error, "invalid_message", "missing turn data", false, "turn");
            return ESP_FAIL;
        }
        if (!copy_json_string(data, "text", out->text, sizeof(out->text), false, error)) {
            return ESP_FAIL;
        }
        cJSON *confidence = cJSON_GetObjectItem(data, "confidence");
        if (confidence != NULL && !cJSON_IsNumber(confidence)) {
            fill_protocol_error(error, "invalid_message", "invalid confidence", false, "turn");
            return ESP_FAIL;
        }
        out->confidence = confidence == NULL ? 0.0 : confidence->valuedouble;
        return ESP_OK;
    }

    case PROTOCOL_MSG_OUTPUT_TEXT:
        if (!copy_json_string(root, "session_id", out->session_id, sizeof(out->session_id), true, error) ||
            !copy_json_string(root, "turn_id", out->turn_id, sizeof(out->turn_id), true, error) ||
            !copy_json_string(root, "trace_id", out->trace_id, sizeof(out->trace_id), false, error) ||
            !read_json_int(root, "chunk_index", &out->chunk_index, false, error) ||
            !copy_json_string(root, "text", out->text, sizeof(out->text), true, error)) {
            return ESP_FAIL;
        }
        return ESP_OK;

    case PROTOCOL_MSG_TURN_DONE:
        if (!copy_json_string(root, "session_id", out->session_id, sizeof(out->session_id), true, error) ||
            !copy_json_string(root, "turn_id", out->turn_id, sizeof(out->turn_id), true, error) ||
            !copy_json_string(root, "trace_id", out->trace_id, sizeof(out->trace_id), false, error) ||
            !read_json_int(root, "output_text_chunks", &out->output_text_chunks, false, error) ||
            !read_json_int(root, "output_binary_chunks", &out->output_binary_chunks, false, error)) {
            return ESP_FAIL;
        }
        return ESP_OK;

    case PROTOCOL_MSG_SESSION_CLOSE:
        if (!copy_json_string(root, "session_id", out->session_id, sizeof(out->session_id), true, error) ||
            !copy_json_string(root, "trace_id", out->trace_id, sizeof(out->trace_id), false, error) ||
            !copy_json_string(root, "reason", out->reason, sizeof(out->reason), true, error)) {
            return ESP_FAIL;
        }
        return ESP_OK;

    case PROTOCOL_MSG_ERROR:
        if (!copy_json_string(root, "code", out->error.code, sizeof(out->error.code), true, error) ||
            !copy_json_string(root, "message", out->error.message, sizeof(out->error.message), true, error) ||
            !read_json_bool(root, "retryable", &out->error.retryable, true, error) ||
            !copy_json_string(root, "scope", out->error.scope, sizeof(out->error.scope), true, error) ||
            !copy_json_string(root, "session_id", out->session_id, sizeof(out->session_id), false, error) ||
            !copy_json_string(root, "turn_id", out->turn_id, sizeof(out->turn_id), false, error) ||
            !copy_json_string(root, "trace_id", out->trace_id, sizeof(out->trace_id), false, error)) {
            return ESP_FAIL;
        }
        return ESP_OK;

    case PROTOCOL_MSG_TURN_TERMINATE_ACK:
        if (!copy_json_string(root, "session_id", out->session_id, sizeof(out->session_id), true, error) ||
            !copy_json_string(root, "turn_id", out->turn_id, sizeof(out->turn_id), true, error) ||
            !copy_json_string(root, "trace_id", out->trace_id, sizeof(out->trace_id), false, error) ||
            !read_json_bool(root, "accepted", &out->accepted, true, error) ||
            !copy_json_string(root, "reason", out->reason, sizeof(out->reason), true, error)) {
            return ESP_FAIL;
        }
        return ESP_OK;

    default:
        fill_protocol_error(error, "unsupported_message_type", "unsupported message type", false, "connection");
        return ESP_FAIL;
    }
}
