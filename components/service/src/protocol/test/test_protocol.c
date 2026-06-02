#include "test.h"

#if TEST_PROTOCOL_ENABLED

#include <math.h>
#include <string.h>

#include "cJSON.h"
#include "esp_err.h"
#include "esp_log.h"
#include "protocol.h"

static const char *TAG = "test_protocol";

static bool expect_string(cJSON *root, const char *name, const char *expected)
{
    cJSON *item = cJSON_GetObjectItem(root, name);
    if (!cJSON_IsString(item) || strcmp(item->valuestring, expected) != 0) {
        ESP_LOGE(TAG, "EXPECT_STRING: FAIL name=%s", name);
        return false;
    }
    return true;
}

static bool expect_bool(cJSON *root, const char *name, bool expected)
{
    cJSON *item = cJSON_GetObjectItem(root, name);
    if (!cJSON_IsBool(item) || cJSON_IsTrue(item) != expected) {
        ESP_LOGE(TAG, "EXPECT_BOOL: FAIL name=%s", name);
        return false;
    }
    return true;
}

static bool expect_media_config(cJSON *root, const char *name)
{
    cJSON *media = cJSON_GetObjectItem(root, name);
    if (!cJSON_IsObject(media)) {
        ESP_LOGE(TAG, "EXPECT_MEDIA: FAIL name=%s", name);
        return false;
    }
    if (!expect_string(media, "media_type", "audio") || !expect_string(media, "format", "pcm_s16le")) {
        return false;
    }
    cJSON *sample_rate = cJSON_GetObjectItem(media, "sample_rate");
    cJSON *channels = cJSON_GetObjectItem(media, "channels");
    cJSON *bits = cJSON_GetObjectItem(media, "bits_per_sample");
    if (!cJSON_IsNumber(sample_rate) || sample_rate->valueint != 16000 || !cJSON_IsNumber(channels) || channels->valueint != 1 ||
        !cJSON_IsNumber(bits) || bits->valueint != 16) {
        ESP_LOGE(TAG, "EXPECT_MEDIA: FAIL fixed profile name=%s", name);
        return false;
    }
    return true;
}

static cJSON *parse_built_json(char *json, size_t json_len)
{
    cJSON *root = cJSON_ParseWithLength(json, json_len);
    if (!cJSON_IsObject(root)) {
        ESP_LOGE(TAG, "PARSE_BUILT_JSON: FAIL");
        cJSON_Delete(root);
        return NULL;
    }
    return root;
}

static bool test_session_start_builds_fixed_media_profile(void)
{
    char json[PROTOCOL_JSON_MAX_LEN];
    size_t json_len = 0;
    esp_err_t ret = protocol_build_session_start("client_001", "trace_001", json, sizeof(json), &json_len);
    if (ret != ESP_OK || json_len == 0) {
        ESP_LOGE(TAG, "SESSION_START_BUILD: FAIL ret=%s len=%u", esp_err_to_name(ret), (unsigned)json_len);
        return false;
    }

    cJSON *root = parse_built_json(json, json_len);
    if (root == NULL) {
        return false;
    }

    bool ok = expect_string(root, "type", "session_start") && expect_string(root, "protocol_version", PROTOCOL_VERSION) &&
              expect_string(root, "client_id", "client_001") && expect_string(root, "trace_id", "trace_001") &&
              expect_media_config(root, "input_media_config") && expect_media_config(root, "output_media_config");
    cJSON_Delete(root);
    return ok;
}

static bool test_session_start_ack_parses_fixed_media_profile(void)
{
    const char json[] = "{\"type\":\"session_start_ack\",\"accepted\":true,\"client_id\":\"client_001\",\"session_id\":\"sess_001\","
                        "\"trace_id\":\"trace_001\",\"input_media_config\":{\"media_type\":\"audio\",\"format\":\"pcm_s16le\","
                        "\"sample_rate\":16000,\"channels\":1,\"bits_per_sample\":16},\"output_media_config\":{\"media_type\":\"audio\","
                        "\"format\":\"pcm_s16le\",\"sample_rate\":16000,\"channels\":1,\"bits_per_sample\":16}}";
    protocol_message_t msg;
    protocol_error_t error;
    esp_err_t ret = protocol_parse_text(json, strlen(json), &msg, &error);
    if (ret != ESP_OK || msg.type != PROTOCOL_MSG_SESSION_START_ACK || !msg.accepted || strcmp(msg.session_id, "sess_001") != 0 ||
        strcmp(msg.client_id, "client_001") != 0 || msg.input_media_config.sample_rate != 16000 || msg.output_media_config.channels != 1) {
        ESP_LOGE(TAG, "SESSION_START_ACK_PARSE: FAIL ret=%s error=%s", esp_err_to_name(ret), error.code);
        return false;
    }
    return true;
}

static bool test_wake_start_builds_session_wakeup(void)
{
    char json[PROTOCOL_JSON_MAX_LEN];
    size_t json_len = 0;
    esp_err_t ret = protocol_build_wake_start("sess_001", "trace_002", "wake_word", true, json, sizeof(json), &json_len);
    if (ret != ESP_OK || json_len == 0) {
        ESP_LOGE(TAG, "WAKE_START_BUILD: FAIL ret=%s", esp_err_to_name(ret));
        return false;
    }

    cJSON *root = parse_built_json(json, json_len);
    if (root == NULL) {
        return false;
    }

    bool ok = expect_string(root, "type", "wake_start") && expect_string(root, "session_id", "sess_001") &&
              expect_string(root, "trace_id", "trace_002") && expect_string(root, "reason", "wake_word") &&
              expect_bool(root, "cold_start_warmup", true);
    cJSON_Delete(root);
    return ok;
}

static bool test_turn_new_parses_input_text(void)
{
    const char json[] = "{\"type\":\"turn_new\",\"session_id\":\"sess_001\",\"turn_id\":\"turn_001\",\"trace_id\":\"trace_003\","
                        "\"data\":{\"text\":\"hello\",\"confidence\":0.91}}";
    protocol_message_t msg;
    protocol_error_t error;
    esp_err_t ret = protocol_parse_text(json, strlen(json), &msg, &error);
    if (ret != ESP_OK || msg.type != PROTOCOL_MSG_TURN_NEW || strcmp(msg.session_id, "sess_001") != 0 ||
        strcmp(msg.turn_id, "turn_001") != 0 || strcmp(msg.text, "hello") != 0 || fabs(msg.confidence - 0.91) > 0.001) {
        ESP_LOGE(TAG, "TURN_NEW_PARSE: FAIL ret=%s error=%s", esp_err_to_name(ret), error.code);
        return false;
    }
    return true;
}

static bool test_output_text_parses_chunk(void)
{
    const char json[] = "{\"type\":\"output_text\",\"session_id\":\"sess_001\",\"turn_id\":\"turn_001\",\"chunk_index\":2,"
                        "\"text\":\"answer\"}";
    protocol_message_t msg;
    protocol_error_t error;
    esp_err_t ret = protocol_parse_text(json, strlen(json), &msg, &error);
    if (ret != ESP_OK || msg.type != PROTOCOL_MSG_OUTPUT_TEXT || strcmp(msg.turn_id, "turn_001") != 0 || msg.chunk_index != 2 ||
        strcmp(msg.text, "answer") != 0) {
        ESP_LOGE(TAG, "OUTPUT_TEXT_PARSE: FAIL ret=%s error=%s", esp_err_to_name(ret), error.code);
        return false;
    }
    return true;
}

static bool test_turn_done_parses_counts(void)
{
    const char json[] = "{\"type\":\"turn_done\",\"session_id\":\"sess_001\",\"turn_id\":\"turn_001\",\"output_text_chunks\":1,"
                        "\"output_binary_chunks\":3}";
    protocol_message_t msg;
    protocol_error_t error;
    esp_err_t ret = protocol_parse_text(json, strlen(json), &msg, &error);
    if (ret != ESP_OK || msg.type != PROTOCOL_MSG_TURN_DONE || msg.output_text_chunks != 1 || msg.output_binary_chunks != 3) {
        ESP_LOGE(TAG, "TURN_DONE_PARSE: FAIL ret=%s error=%s", esp_err_to_name(ret), error.code);
        return false;
    }
    return true;
}

static bool test_session_close_builds_and_parses_reason(void)
{
    char json[PROTOCOL_JSON_MAX_LEN];
    size_t json_len = 0;
    esp_err_t ret = protocol_build_session_close("sess_001", "trace_004", "client_request", json, sizeof(json), &json_len);
    if (ret != ESP_OK || json_len == 0) {
        ESP_LOGE(TAG, "SESSION_CLOSE_BUILD: FAIL ret=%s", esp_err_to_name(ret));
        return false;
    }

    protocol_message_t msg;
    protocol_error_t error;
    ret = protocol_parse_text(json, json_len, &msg, &error);
    if (ret != ESP_OK || msg.type != PROTOCOL_MSG_SESSION_CLOSE || strcmp(msg.session_id, "sess_001") != 0 ||
        strcmp(msg.reason, "client_request") != 0) {
        ESP_LOGE(TAG, "SESSION_CLOSE_PARSE: FAIL ret=%s error=%s", esp_err_to_name(ret), error.code);
        return false;
    }
    return true;
}

static bool test_turn_terminate_builds_and_ack_parses(void)
{
    char json[PROTOCOL_JSON_MAX_LEN];
    size_t json_len = 0;
    esp_err_t ret = protocol_build_turn_terminate("sess_001",
                                                  "turn_002",
                                                  "key_click_interrupt_001",
                                                  "key_click",
                                                  json,
                                                  sizeof(json),
                                                  &json_len);
    if (ret != ESP_OK || json_len == 0) {
        ESP_LOGE(TAG, "TURN_TERMINATE_BUILD: FAIL ret=%s", esp_err_to_name(ret));
        return false;
    }

    cJSON *root = parse_built_json(json, json_len);
    if (root == NULL) {
        return false;
    }
    bool build_ok = expect_string(root, "type", "turn_terminate") &&
                    expect_string(root, "session_id", "sess_001") &&
                    expect_string(root, "turn_id", "turn_002") &&
                    expect_string(root, "trace_id", "key_click_interrupt_001") &&
                    expect_string(root, "reason", "key_click");
    cJSON_Delete(root);
    if (!build_ok) {
        return false;
    }

    const char ack_json[] = "{\"type\":\"turn_terminate_ack\",\"session_id\":\"sess_001\",\"turn_id\":\"turn_002\","
                            "\"trace_id\":\"key_click_interrupt_001\",\"accepted\":true,\"reason\":\"key_click\"}";
    protocol_message_t msg;
    protocol_error_t error;
    ret = protocol_parse_text(ack_json, strlen(ack_json), &msg, &error);
    if (ret != ESP_OK || msg.type != PROTOCOL_MSG_TURN_TERMINATE_ACK || !msg.accepted ||
        strcmp(msg.session_id, "sess_001") != 0 || strcmp(msg.turn_id, "turn_002") != 0 ||
        strcmp(msg.reason, "key_click") != 0) {
        ESP_LOGE(TAG, "TURN_TERMINATE_ACK_PARSE: FAIL ret=%s error=%s", esp_err_to_name(ret), error.code);
        return false;
    }
    return true;
}

static bool test_error_builds_and_parses_scope(void)
{
    protocol_error_t source = {
        .code = "server_busy",
        .message = "server is busy",
        .retryable = true,
        .scope = "session",
    };
    char json[PROTOCOL_JSON_MAX_LEN];
    size_t json_len = 0;
    esp_err_t ret = protocol_build_error(&source, "sess_001", "turn_001", "trace_005", json, sizeof(json), &json_len);
    if (ret != ESP_OK || json_len == 0) {
        ESP_LOGE(TAG, "ERROR_BUILD: FAIL ret=%s", esp_err_to_name(ret));
        return false;
    }

    protocol_message_t msg;
    protocol_error_t error;
    ret = protocol_parse_text(json, json_len, &msg, &error);
    if (ret != ESP_OK || msg.type != PROTOCOL_MSG_ERROR || strcmp(msg.error.code, "server_busy") != 0 || !msg.error.retryable ||
        strcmp(msg.session_id, "sess_001") != 0 || strcmp(msg.turn_id, "turn_001") != 0) {
        ESP_LOGE(TAG, "ERROR_PARSE: FAIL ret=%s error=%s", esp_err_to_name(ret), error.code);
        return false;
    }
    return true;
}

static bool expect_parse_error(const char *json, const char *code)
{
    protocol_message_t msg;
    protocol_error_t error;
    esp_err_t ret = protocol_parse_text(json, strlen(json), &msg, &error);
    if (ret == ESP_OK || strcmp(error.code, code) != 0) {
        ESP_LOGE(TAG, "EXPECT_PARSE_ERROR: FAIL ret=%s got=%s expected=%s", esp_err_to_name(ret), error.code, code);
        return false;
    }
    return true;
}

static bool test_protocol_errors_are_reported(void)
{
    if (!expect_parse_error("not-json", "invalid_json")) {
        return false;
    }
    if (!expect_parse_error("[]", "invalid_json")) {
        return false;
    }
    if (!expect_parse_error("{\"type\":\"unknown\"}", "unsupported_message_type")) {
        return false;
    }
    if (!expect_parse_error("{\"type\":\"output_text\",\"session_id\":\"sess_001\",\"turn_id\":\"turn_001\"}", "invalid_message")) {
        return false;
    }

    const char media_mismatch[] = "{\"type\":\"session_start_ack\",\"accepted\":true,\"session_id\":\"sess_001\","
                                  "\"input_media_config\":{\"media_type\":\"audio\",\"format\":\"pcm_s16le\",\"sample_rate\":8000,"
                                  "\"channels\":1,\"bits_per_sample\":16},\"output_media_config\":{\"media_type\":\"audio\","
                                  "\"format\":\"pcm_s16le\",\"sample_rate\":16000,\"channels\":1,\"bits_per_sample\":16}}";
    if (!expect_parse_error(media_mismatch, "invalid_media_config")) {
        return false;
    }

    char long_text[420];
    memset(long_text, 'a', sizeof(long_text));
    long_text[sizeof(long_text) - 1] = '\0';
    char long_json[640];
    snprintf(long_json,
             sizeof(long_json),
             "{\"type\":\"output_text\",\"session_id\":\"sess_001\",\"turn_id\":\"turn_001\",\"text\":\"%s\"}",
             long_text);
    return expect_parse_error(long_json, "invalid_message");
}

void test_run_protocol(void)
{
    ESP_LOGW(TAG, "TEST_PROTOCOL: START");
    if (!test_session_start_builds_fixed_media_profile()) {
        return;
    }
    if (!test_session_start_ack_parses_fixed_media_profile()) {
        return;
    }
    if (!test_wake_start_builds_session_wakeup()) {
        return;
    }
    if (!test_turn_new_parses_input_text()) {
        return;
    }
    if (!test_output_text_parses_chunk()) {
        return;
    }
    if (!test_turn_done_parses_counts()) {
        return;
    }
    if (!test_session_close_builds_and_parses_reason()) {
        return;
    }
    if (!test_turn_terminate_builds_and_ack_parses()) {
        return;
    }
    if (!test_error_builds_and_parses_scope()) {
        return;
    }
    if (!test_protocol_errors_are_reported()) {
        return;
    }
    ESP_LOGW(TAG, "TEST_PROTOCOL: PASS");
}

#endif
