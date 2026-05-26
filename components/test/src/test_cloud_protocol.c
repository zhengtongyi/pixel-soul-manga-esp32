#include "test.h"

#if TEST_CLOUD_PROTOCOL_ENABLED

#include <string.h>

#include "cloud_protocol.h"
#include "esp_err.h"
#include "esp_log.h"

static const char *TAG = "test_cloud_protocol";

static bool expect_ok(const char *label, esp_err_t ret)
{
    if (ret == ESP_OK) {
        ESP_LOGW(TAG, "%s: PASS", label);
        return true;
    }
    ESP_LOGE(TAG, "%s: FAIL err=%s", label, esp_err_to_name(ret));
    return false;
}

static bool expect_err(const char *label, esp_err_t ret)
{
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "%s: PASS err=%s", label, esp_err_to_name(ret));
        return true;
    }
    ESP_LOGE(TAG, "%s: FAIL", label);
    return false;
}

void test_run_cloud_protocol(void)
{
    ESP_LOGW(TAG, "TEST_CLOUD_PROTOCOL: START");

    char buf[1024];
    size_t len = 0;
    cloud_audio_stream_config_t input;
    cloud_audio_stream_config_t output;
    cloud_protocol_message_t msg;

    cloud_protocol_default_audio_config(&input);
    cloud_protocol_default_audio_config(&output);

    bool ok = true;
    ok = expect_ok("TEST_CLOUD_PROTOCOL_BUILD_SESSION_START",
                   cloud_protocol_build_session_start(buf,
                                                      sizeof(buf),
                                                      "device_test",
                                                      &input,
                                                      &output,
                                                      "trace_session",
                                                      &len)) && ok;
    ok = ok && strstr(buf, "\"type\":\"session_start\"") != NULL;
    ok = ok && strstr(buf, "\"protocol_version\":\"ai-session-ws/1\"") != NULL;
    ok = ok && strstr(buf, "\"client_id\":\"device_test\"") != NULL;
    ok = ok && strstr(buf, "\"input_media_config\"") != NULL;
    ok = ok && strstr(buf, "\"output_media_config\"") != NULL;
    ok = ok && strstr(buf, "\"media_type\":\"audio\"") != NULL;
    ok = ok && strstr(buf, "\"sample_rate\":16000") != NULL;
    ok = ok && strstr(buf, "\"device_id\"") == NULL;
    ok = ok && strstr(buf, "\"input_audio_config\"") == NULL;
    ok = ok && strstr(buf, "\"trace_id\":\"trace_session\"") != NULL;

    ok = expect_ok("TEST_CLOUD_PROTOCOL_BUILD_WAKE_START",
                   cloud_protocol_build_wake_start(buf,
                                                   sizeof(buf),
                                                   "sess_test",
                                                   "wake_word",
                                                   true,
                                                   "trace_wake",
                                                   &len)) && ok;
    ok = ok && strstr(buf, "\"type\":\"wake_start\"") != NULL;
    ok = ok && strstr(buf, "\"session_id\":\"sess_test\"") != NULL;
    ok = ok && strstr(buf, "\"reason\":\"wake_word\"") != NULL;
    ok = ok && strstr(buf, "\"cold_start_warmup\":true") != NULL;
    ok = ok && strstr(buf, "\"turn_id\"") == NULL;
    ok = ok && strstr(buf, "\"trace_id\":\"trace_wake\"") != NULL;

    ok = expect_ok("TEST_CLOUD_PROTOCOL_BUILD_SESSION_CLOSE",
                   cloud_protocol_build_session_close(buf,
                                                      sizeof(buf),
                                                      "sess_test",
                                                      "server_message_timeout",
                                                      "trace_close",
                                                      &len)) && ok;
    ok = ok && strstr(buf, "\"type\":\"session_close\"") != NULL;
    ok = ok && strstr(buf, "\"reason\":\"server_message_timeout\"") != NULL;
    ok = ok && strstr(buf, "\"trace_id\":\"trace_close\"") != NULL;

    ok = expect_ok("TEST_CLOUD_PROTOCOL_BUILD_CLIENT_INTERNAL_CLOSE",
                   cloud_protocol_build_session_close(buf,
                                                      sizeof(buf),
                                                      "sess_test",
                                                      "client_internal_error",
                                                      "trace_internal",
                                                      &len)) && ok;
    ok = ok && strstr(buf, "\"reason\":\"client_internal_error\"") != NULL;

    ok = expect_ok("TEST_CLOUD_PROTOCOL_BUILD_ERROR",
                   cloud_protocol_build_error(buf,
                                              sizeof(buf),
                                              "session_id_mismatch",
                                              "session_id does not match active session",
                                              false,
                                              "session",
                                              "sess_test",
                                              NULL,
                                              "trace_error",
                                              &len)) && ok;
    ok = ok && strstr(buf, "\"type\":\"error\"") != NULL;
    ok = ok && strstr(buf, "\"code\":\"session_id_mismatch\"") != NULL;
    ok = ok && strstr(buf, "\"retryable\":false") != NULL;
    ok = ok && strstr(buf, "\"scope\":\"session\"") != NULL;
    ok = ok && strstr(buf, "\"session_id\":\"sess_test\"") != NULL;
    ok = ok && strstr(buf, "\"trace_id\":\"trace_error\"") != NULL;

    const char *session_ack =
        "{\"type\":\"session_start_ack\",\"accepted\":true,\"client_id\":\"device_test\","
        "\"session_id\":\"sess_test\","
        "\"input_media_config\":{\"media_type\":\"audio\",\"format\":\"pcm_s16le\",\"sample_rate\":16000,\"channels\":1,\"bits_per_sample\":16},"
        "\"output_media_config\":{\"media_type\":\"audio\",\"format\":\"pcm_s16le\",\"sample_rate\":16000,\"channels\":1,\"bits_per_sample\":16}}";
    ok = expect_ok("TEST_CLOUD_PROTOCOL_PARSE_SESSION_START_ACK",
                   cloud_protocol_parse_text(session_ack, strlen(session_ack), &msg)) && ok;
    ok = ok && msg.type == CLOUD_PROTOCOL_MSG_SESSION_START_ACK;
    ok = ok && msg.accepted;
    ok = ok && strcmp(msg.client_id, "device_test") == 0;
    ok = ok && strcmp(msg.session_id, "sess_test") == 0;
    ok = ok && strcmp(msg.input_audio_config.media_type, "audio") == 0;
    ok = ok && strcmp(msg.output_audio_config.media_type, "audio") == 0;

    const char *session_ack_missing_media_type =
        "{\"type\":\"session_start_ack\",\"accepted\":true,\"client_id\":\"device_test\","
        "\"session_id\":\"sess_test\","
        "\"input_media_config\":{\"format\":\"pcm_s16le\",\"sample_rate\":16000,\"channels\":1,\"bits_per_sample\":16},"
        "\"output_media_config\":{\"media_type\":\"audio\",\"format\":\"pcm_s16le\",\"sample_rate\":16000,\"channels\":1,\"bits_per_sample\":16}}";
    ok = expect_err("TEST_CLOUD_PROTOCOL_REJECT_ACK_MISSING_MEDIA_TYPE",
                    cloud_protocol_parse_text(session_ack_missing_media_type,
                                              strlen(session_ack_missing_media_type),
                                              &msg)) && ok;

    const char *session_ack_wrong_media_type =
        "{\"type\":\"session_start_ack\",\"accepted\":true,\"client_id\":\"device_test\","
        "\"session_id\":\"sess_test\","
        "\"input_media_config\":{\"media_type\":\"video\",\"format\":\"pcm_s16le\",\"sample_rate\":16000,\"channels\":1,\"bits_per_sample\":16},"
        "\"output_media_config\":{\"media_type\":\"audio\",\"format\":\"pcm_s16le\",\"sample_rate\":16000,\"channels\":1,\"bits_per_sample\":16}}";
    ok = expect_err("TEST_CLOUD_PROTOCOL_REJECT_ACK_WRONG_MEDIA_TYPE",
                    cloud_protocol_parse_text(session_ack_wrong_media_type,
                                              strlen(session_ack_wrong_media_type),
                                              &msg)) && ok;

    const char *turn_new =
        "{\"type\":\"turn_new\",\"session_id\":\"sess_test\",\"turn_id\":\"turn_1\","
        "\"data\":{\"text\":\"input text\",\"confidence\":0.91}}";
    ok = expect_ok("TEST_CLOUD_PROTOCOL_PARSE_TURN_NEW",
                   cloud_protocol_parse_text(turn_new, strlen(turn_new), &msg)) && ok;
    ok = ok && msg.type == CLOUD_PROTOCOL_MSG_TURN_NEW;
    ok = ok && strcmp(msg.session_id, "sess_test") == 0;
    ok = ok && strcmp(msg.turn_id, "turn_1") == 0;
    ok = ok && strcmp(msg.text, "input text") == 0;

    const char *output_text =
        "{\"type\":\"output_text\",\"session_id\":\"sess_test\",\"turn_id\":\"turn_1\","
        "\"chunk_index\":2,\"text\":\"cloud reply\"}";
    ok = expect_ok("TEST_CLOUD_PROTOCOL_PARSE_OUTPUT_TEXT",
                   cloud_protocol_parse_text(output_text, strlen(output_text), &msg)) && ok;
    ok = ok && msg.type == CLOUD_PROTOCOL_MSG_OUTPUT_TEXT;
    ok = ok && strcmp(msg.text, "cloud reply") == 0;
    ok = ok && msg.chunk_index == 2;

    const char *turn_done =
        "{\"type\":\"turn_done\",\"session_id\":\"sess_test\",\"turn_id\":\"turn_1\"}";
    ok = expect_ok("TEST_CLOUD_PROTOCOL_PARSE_TURN_DONE",
                   cloud_protocol_parse_text(turn_done, strlen(turn_done), &msg)) && ok;
    ok = ok && msg.type == CLOUD_PROTOCOL_MSG_TURN_DONE;
    ok = ok && strcmp(msg.turn_id, "turn_1") == 0;

    const char *session_close =
        "{\"type\":\"session_close\",\"session_id\":\"sess_test\",\"reason\":\"input_audio_idle_timeout\"}";
    ok = expect_ok("TEST_CLOUD_PROTOCOL_PARSE_SESSION_CLOSE",
                   cloud_protocol_parse_text(session_close, strlen(session_close), &msg)) && ok;
    ok = ok && msg.type == CLOUD_PROTOCOL_MSG_SESSION_CLOSE;
    ok = ok && strcmp(msg.reason, "input_audio_idle_timeout") == 0;

    const char *session_close_without_id =
        "{\"type\":\"session_close\",\"reason\":\"input_audio_idle_timeout\"}";
    ok = expect_ok("TEST_CLOUD_PROTOCOL_PARSE_SESSION_CLOSE_WITHOUT_ID",
                   cloud_protocol_parse_text(session_close_without_id, strlen(session_close_without_id), &msg)) && ok;
    ok = ok && msg.type == CLOUD_PROTOCOL_MSG_SESSION_CLOSE;
    ok = ok && msg.session_id[0] == '\0';

    const char *session_close_empty_id =
        "{\"type\":\"session_close\",\"session_id\":\"\",\"reason\":\"input_audio_idle_timeout\"}";
    ok = expect_ok("TEST_CLOUD_PROTOCOL_PARSE_SESSION_CLOSE_EMPTY_ID",
                   cloud_protocol_parse_text(session_close_empty_id, strlen(session_close_empty_id), &msg)) && ok;
    ok = ok && msg.type == CLOUD_PROTOCOL_MSG_SESSION_CLOSE;
    ok = ok && msg.session_id[0] == '\0';

    const char *session_close_without_id_or_reason =
        "{\"type\":\"session_close\"}";
    ok = expect_ok("TEST_CLOUD_PROTOCOL_PARSE_SESSION_CLOSE_WITHOUT_ID_OR_REASON",
                   cloud_protocol_parse_text(session_close_without_id_or_reason,
                                             strlen(session_close_without_id_or_reason),
                                             &msg)) && ok;
    ok = ok && msg.type == CLOUD_PROTOCOL_MSG_SESSION_CLOSE;
    ok = ok && msg.session_id[0] == '\0';
    ok = ok && msg.reason[0] == '\0';

    const char *session_close_current_without_reason =
        "{\"type\":\"session_close\",\"session_id\":\"sess_test\"}";
    ok = expect_ok("TEST_CLOUD_PROTOCOL_PARSE_SESSION_CLOSE_WITHOUT_REASON",
                   cloud_protocol_parse_text(session_close_current_without_reason,
                                             strlen(session_close_current_without_reason),
                                             &msg)) && ok;
    ok = ok && msg.type == CLOUD_PROTOCOL_MSG_SESSION_CLOSE;
    ok = ok && strcmp(msg.session_id, "sess_test") == 0;
    ok = ok && msg.reason[0] == '\0';

    const char *server_busy =
        "{\"type\":\"error\",\"code\":\"server_busy\",\"message\":\"busy\","
        "\"retryable\":true,\"scope\":\"session\",\"session_id\":\"sess_test\"}";
    ok = expect_ok("TEST_CLOUD_PROTOCOL_PARSE_SERVER_BUSY",
                   cloud_protocol_parse_text(server_busy, strlen(server_busy), &msg)) && ok;
    ok = ok && msg.type == CLOUD_PROTOCOL_MSG_ERROR;
    ok = ok && strcmp(msg.code, "server_busy") == 0;
    ok = ok && msg.retryable;
    ok = ok && strcmp(msg.scope, "session") == 0;

    const char *unsupported =
        "{\"type\":\"unsupported_control\",\"session_id\":\"sess_test\",\"turn_id\":\"turn_1\"}";
    ok = expect_err("TEST_CLOUD_PROTOCOL_REJECT_UNKNOWN_TYPE",
                    cloud_protocol_parse_text(unsupported, strlen(unsupported), &msg)) && ok;

    if (ok) {
        ESP_LOGW(TAG, "TEST_CLOUD_PROTOCOL: PASS");
    } else {
        ESP_LOGE(TAG, "TEST_CLOUD_PROTOCOL: FAIL");
    }
}

#endif
