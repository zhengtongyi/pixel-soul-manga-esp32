#include "test.h"

#if TEST_WS_CLIENT_CONTRACT_ENABLED

#include <string.h>

#include "esp_err.h"
#include "esp_log.h"
#include "ws_client.h"

static const char *TAG = "test_ws_client_contract";

static bool expect_true(const char *label, bool ok)
{
    if (ok) {
        ESP_LOGW(TAG, "%s: PASS", label);
        return true;
    }
    ESP_LOGE(TAG, "%s: FAIL", label);
    return false;
}

static ws_client_t *make_test_client(size_t pcm_buffer_size)
{
    ws_client_config_t config;
    ws_client_t *client = NULL;

    ws_client_config_init_defaults(&config);
    config.uri = "ws://test.local";
    config.device_id = "device_contract";
    config.pcm_buffer_size = pcm_buffer_size;
    config.output_audio_config.sample_rate = 16000;
    config.output_audio_config.channels = 1;
    config.output_audio_config.bits_per_sample = 16;

    if (ws_client_create(&client, &config) != ESP_OK) {
        return NULL;
    }
    if (ws_client_test_open(client) != ESP_OK) {
        ws_client_destroy(client);
        return NULL;
    }
    return client;
}

static bool recv_one_text(const char *json, ws_client_result_t *result, ws_client_result_type_t expected_type)
{
    const ws_client_test_frame_t frames[] = {
        {
            .type = WS_CLIENT_TEST_FRAME_TEXT,
            .data = json,
            .len = strlen(json),
        },
    };
    ws_client_t *client = make_test_client(1024);
    bool ok = true;

    if (client == NULL) {
        return false;
    }

    ws_client_test_set_frames(client, frames, 1);
    esp_err_t ret = ws_client_recv_next_timeout(client, result, 10);

    ok = expect_true("TEST_WS_CLIENT_CONTRACT_TEXT_RET", ret == ESP_OK) && ok;
    ok = expect_true("TEST_WS_CLIENT_CONTRACT_TEXT_TYPE",
                     result->type == expected_type) && ok;

    ws_client_destroy(client);
    return ok;
}

static bool test_session_start_ack_frame(void)
{
    ws_client_result_t result;
    const char *ack =
        "{\"type\":\"session_start_ack\",\"accepted\":true,\"client_id\":\"device_contract\","
        "\"session_id\":\"sess_contract\","
        "\"input_media_config\":{\"media_type\":\"audio\",\"format\":\"pcm_s16le\",\"sample_rate\":16000,\"channels\":1,\"bits_per_sample\":16},"
        "\"output_media_config\":{\"media_type\":\"audio\",\"format\":\"pcm_s16le\",\"sample_rate\":16000,\"channels\":1,\"bits_per_sample\":16}}";

    bool ok = recv_one_text(ack, &result, WS_CLIENT_RESULT_SESSION_START_ACK);
    ok = expect_true("TEST_WS_CLIENT_CONTRACT_ACK_FIELDS",
                     result.accepted &&
                     strcmp(result.client_id, "device_contract") == 0 &&
                     strcmp(result.session_id, "sess_contract") == 0 &&
                     result.output_audio_config.sample_rate == 16000) && ok;
    return ok;
}

static bool test_turn_text_and_done_frames(void)
{
    ws_client_result_t result;
    const char *turn_new =
        "{\"type\":\"turn_new\",\"session_id\":\"sess_contract\",\"turn_id\":\"turn_1\","
        "\"data\":{\"text\":\"input text\"}}";
    const char *output_text =
        "{\"type\":\"output_text\",\"session_id\":\"sess_contract\",\"turn_id\":\"turn_1\","
        "\"chunk_index\":1,\"text\":\"reply\"}";
    const char *turn_done =
        "{\"type\":\"turn_done\",\"session_id\":\"sess_contract\",\"turn_id\":\"turn_1\"}";

    bool ok = recv_one_text(turn_new, &result, WS_CLIENT_RESULT_TURN_NEW);
    ok = expect_true("TEST_WS_CLIENT_CONTRACT_TURN_NEW_FIELDS",
                     strcmp(result.session_id, "sess_contract") == 0 &&
                     strcmp(result.turn_id, "turn_1") == 0 &&
                     strcmp(result.text, "input text") == 0) && ok;

    ok = recv_one_text(output_text, &result, WS_CLIENT_RESULT_OUTPUT_TEXT) && ok;
    ok = expect_true("TEST_WS_CLIENT_CONTRACT_OUTPUT_TEXT_FIELDS",
                     strcmp(result.text, "reply") == 0 &&
                     result.chunk_index == 1) && ok;

    ok = recv_one_text(turn_done, &result, WS_CLIENT_RESULT_TURN_DONE) && ok;
    ok = expect_true("TEST_WS_CLIENT_CONTRACT_TURN_DONE_FIELDS",
                     strcmp(result.turn_id, "turn_1") == 0) && ok;
    return ok;
}

static bool test_session_close_frame_waits_for_ai_service_decision(void)
{
    const char session_close[] =
        "{\"type\":\"session_close\",\"session_id\":\"sess_contract\","
        "\"reason\":\"input_audio_idle_timeout\"}";
    const ws_client_test_frame_t frames[] = {
        {
            .type = WS_CLIENT_TEST_FRAME_TEXT,
            .data = session_close,
            .len = sizeof(session_close) - 1,
        },
    };
    ws_client_result_t result;
    ws_client_t *client = make_test_client(512);
    bool ok = true;

    if (client == NULL) {
        return false;
    }

    ws_client_test_set_frames(client, frames, 1);
    esp_err_t ret = ws_client_recv_next_timeout(client, &result, 10);

    ok = expect_true("TEST_WS_CLIENT_CONTRACT_CLOSE_RET", ret == ESP_OK) && ok;
    ok = expect_true("TEST_WS_CLIENT_CONTRACT_CLOSE_TYPE",
                     result.type == WS_CLIENT_RESULT_SESSION_CLOSE) && ok;
    ok = expect_true("TEST_WS_CLIENT_CONTRACT_CLOSE_STATE",
                     ws_client_get_state(client) == WS_CLIENT_STATE_CONNECTED &&
                     strcmp(result.reason, "input_audio_idle_timeout") == 0) && ok;

    ws_client_destroy(client);
    return ok;
}

static bool test_stream_data_frame(void)
{
    static const uint8_t pcm[] = {0x01, 0x02, 0x03, 0x04};
    const ws_client_test_frame_t frames[] = {
        {
            .type = WS_CLIENT_TEST_FRAME_BINARY,
            .data = pcm,
            .len = sizeof(pcm),
        },
    };
    ws_client_result_t result;
    ws_client_t *client = make_test_client(64);
    bool ok = true;

    if (client == NULL) {
        return false;
    }

    ws_client_test_set_frames(client, frames, 1);
    esp_err_t ret = ws_client_recv_next_timeout(client, &result, 10);

    ok = expect_true("TEST_WS_CLIENT_CONTRACT_STREAM_RET", ret == ESP_OK) && ok;
    ok = expect_true("TEST_WS_CLIENT_CONTRACT_STREAM_TYPE",
                     result.type == WS_CLIENT_RESULT_STREAM_DATA) && ok;
    ok = expect_true("TEST_WS_CLIENT_CONTRACT_STREAM_LEN",
                     result.pcm_len == sizeof(pcm) &&
                     result.bytes_len == sizeof(pcm)) && ok;
    ok = expect_true("TEST_WS_CLIENT_CONTRACT_STREAM_PCM",
                     result.pcm != NULL &&
                     memcmp(result.pcm, pcm, sizeof(pcm)) == 0) && ok;
    ok = expect_true("TEST_WS_CLIENT_CONTRACT_STREAM_CONFIG",
                     strcmp(result.audio_config.format, "pcm_s16le") == 0 &&
                     result.audio_config.sample_rate == 16000 &&
                     result.audio_config.channels == 1 &&
                     result.audio_config.bits_per_sample == 16) && ok;

    ws_client_destroy(client);
    return ok;
}

static bool test_stream_data_buffer_too_small(void)
{
    static const uint8_t pcm[] = {0x01, 0x02, 0x03, 0x04, 0x05};
    const ws_client_test_frame_t frames[] = {
        {
            .type = WS_CLIENT_TEST_FRAME_BINARY,
            .data = pcm,
            .len = sizeof(pcm),
        },
    };
    ws_client_result_t result;
    ws_client_t *client = make_test_client(4);
    bool ok = true;

    if (client == NULL) {
        return false;
    }

    ws_client_test_set_frames(client, frames, 1);
    esp_err_t ret = ws_client_recv_next_timeout(client, &result, 10);

    ok = expect_true("TEST_WS_CLIENT_CONTRACT_SMALL_RET", ret == ESP_OK) && ok;
    ok = expect_true("TEST_WS_CLIENT_CONTRACT_SMALL_TYPE",
                     result.type == WS_CLIENT_RESULT_TRANSPORT_ERROR) && ok;
    ok = expect_true("TEST_WS_CLIENT_CONTRACT_SMALL_ERROR",
                     result.error == ESP_ERR_INVALID_SIZE &&
                     ws_client_get_state(client) == WS_CLIENT_STATE_ERROR) && ok;

    ws_client_destroy(client);
    return ok;
}

static bool test_unknown_text_message_is_protocol_error(void)
{
    static const char unsupported[] =
        "{\"type\":\"unsupported_control\",\"session_id\":\"sess_test\",\"turn_id\":\"turn_test\"}";
    const ws_client_test_frame_t frames[] = {
        {
            .type = WS_CLIENT_TEST_FRAME_TEXT,
            .data = unsupported,
            .len = sizeof(unsupported) - 1,
        },
    };
    ws_client_result_t result;
    ws_client_t *client = make_test_client(512);
    bool ok = true;

    if (client == NULL) {
        return false;
    }

    ws_client_test_set_frames(client, frames, 1);
    esp_err_t ret = ws_client_recv_next_timeout(client, &result, 10);

    ok = expect_true("TEST_WS_CLIENT_CONTRACT_UNKNOWN_REJECT_RET", ret == ESP_OK) && ok;
    ok = expect_true("TEST_WS_CLIENT_CONTRACT_UNKNOWN_REJECT_TYPE",
                     result.type == WS_CLIENT_RESULT_PROTOCOL_ERROR) && ok;
    ok = expect_true("TEST_WS_CLIENT_CONTRACT_UNKNOWN_REJECT_STATE",
                     ws_client_get_state(client) == WS_CLIENT_STATE_ERROR) && ok;

    ws_client_destroy(client);
    return ok;
}

static bool test_control_messages_include_trace_id(void)
{
    ws_client_t *client = make_test_client(512);
    bool ok = true;

    if (client == NULL) {
        return false;
    }

    esp_err_t ret = ws_client_send_wake_start(client, "sess_contract", "wake_word", true);
    const char *wake_json = ws_client_test_last_sent_json(client);
    ok = expect_true("TEST_WS_CLIENT_CONTRACT_WAKE_TRACE_RET", ret == ESP_OK) && ok;
    ok = expect_true("TEST_WS_CLIENT_CONTRACT_WAKE_TRACE",
                     wake_json != NULL &&
                     strstr(wake_json, "\"type\":\"wake_start\"") != NULL &&
                     strstr(wake_json, "\"trace_id\"") != NULL) && ok;

    ret = ws_client_send_session_close(client, "sess_contract", "client_request");
    const char *close_json = ws_client_test_last_sent_json(client);
    ok = expect_true("TEST_WS_CLIENT_CONTRACT_CLOSE_TRACE_RET", ret == ESP_OK) && ok;
    ok = expect_true("TEST_WS_CLIENT_CONTRACT_CLOSE_TRACE",
                     close_json != NULL &&
                     strstr(close_json, "\"type\":\"session_close\"") != NULL &&
                     strstr(close_json, "\"trace_id\"") != NULL) && ok;

    ws_client_destroy(client);
    client = make_test_client(512);
    if (client == NULL) {
        return false;
    }

    ret = ws_client_send_error(client,
                               "session_id_mismatch",
                               "session_id does not match active session",
                               false,
                               "session",
                               "sess_contract",
                               NULL);
    const char *error_json = ws_client_test_last_sent_json(client);
    ok = expect_true("TEST_WS_CLIENT_CONTRACT_ERROR_TRACE_RET", ret == ESP_OK) && ok;
    ok = expect_true("TEST_WS_CLIENT_CONTRACT_ERROR_TRACE",
                     error_json != NULL &&
                     strstr(error_json, "\"type\":\"error\"") != NULL &&
                     strstr(error_json, "\"code\":\"session_id_mismatch\"") != NULL &&
                     strstr(error_json, "\"scope\":\"session\"") != NULL &&
                     strstr(error_json, "\"trace_id\"") != NULL) && ok;

    ws_client_destroy(client);
    return ok;
}

static bool test_session_start_ack_rejects_non_device_audio_profile(void)
{
    ws_client_result_t result;
    const char *sample_rate_mismatch =
        "{\"type\":\"session_start_ack\",\"accepted\":true,\"client_id\":\"device_contract\","
        "\"session_id\":\"sess_contract\","
        "\"input_media_config\":{\"media_type\":\"audio\",\"format\":\"pcm_s16le\",\"sample_rate\":8000,\"channels\":1,\"bits_per_sample\":16},"
        "\"output_media_config\":{\"media_type\":\"audio\",\"format\":\"pcm_s16le\",\"sample_rate\":16000,\"channels\":1,\"bits_per_sample\":16}}";
    const char *missing_media_type =
        "{\"type\":\"session_start_ack\",\"accepted\":true,\"client_id\":\"device_contract\","
        "\"session_id\":\"sess_contract\","
        "\"input_media_config\":{\"format\":\"pcm_s16le\",\"sample_rate\":16000,\"channels\":1,\"bits_per_sample\":16},"
        "\"output_media_config\":{\"media_type\":\"audio\",\"format\":\"pcm_s16le\",\"sample_rate\":16000,\"channels\":1,\"bits_per_sample\":16}}";
    const char *output_video =
        "{\"type\":\"session_start_ack\",\"accepted\":true,\"client_id\":\"device_contract\","
        "\"session_id\":\"sess_contract\","
        "\"input_media_config\":{\"media_type\":\"audio\",\"format\":\"pcm_s16le\",\"sample_rate\":16000,\"channels\":1,\"bits_per_sample\":16},"
        "\"output_media_config\":{\"media_type\":\"video\",\"format\":\"pcm_s16le\",\"sample_rate\":16000,\"channels\":1,\"bits_per_sample\":16}}";
    const ws_client_test_frame_t frames[] = {
        {
            .type = WS_CLIENT_TEST_FRAME_TEXT,
            .data = sample_rate_mismatch,
            .len = strlen(sample_rate_mismatch),
        },
        {
            .type = WS_CLIENT_TEST_FRAME_TEXT,
            .data = missing_media_type,
            .len = strlen(missing_media_type),
        },
        {
            .type = WS_CLIENT_TEST_FRAME_TEXT,
            .data = output_video,
            .len = strlen(output_video),
        },
    };
    bool ok = true;

    for (size_t i = 0; i < sizeof(frames) / sizeof(frames[0]); ++i) {
        ws_client_t *client = make_test_client(1024);
        if (client == NULL) {
            return false;
        }

        ws_client_test_set_frames(client, &frames[i], 1);
        esp_err_t ret = ws_client_recv_next_timeout(client, &result, 10);

        ok = expect_true("TEST_WS_CLIENT_CONTRACT_ACK_PROFILE_RET", ret == ESP_OK) && ok;
        ok = expect_true("TEST_WS_CLIENT_CONTRACT_ACK_PROFILE_REJECT",
                         result.type == WS_CLIENT_RESULT_PROTOCOL_ERROR &&
                         ws_client_get_state(client) == WS_CLIENT_STATE_ERROR) && ok;

        ws_client_destroy(client);
    }
    return ok;
}

static bool test_unsupported_frame_is_protocol_error(void)
{
    const ws_client_test_frame_t frames[] = {
        {
            .type = WS_CLIENT_TEST_FRAME_UNSUPPORTED,
            .len = 1,
        },
    };
    ws_client_result_t result;
    ws_client_t *client = make_test_client(64);
    bool ok = true;

    if (client == NULL) {
        return false;
    }

    ws_client_test_set_frames(client, frames, 1);
    esp_err_t ret = ws_client_recv_next_timeout(client, &result, 10);

    ok = expect_true("TEST_WS_CLIENT_CONTRACT_UNSUPPORTED_RET", ret == ESP_OK) && ok;
    ok = expect_true("TEST_WS_CLIENT_CONTRACT_UNSUPPORTED_TYPE",
                     result.type == WS_CLIENT_RESULT_PROTOCOL_ERROR) && ok;

    ws_client_destroy(client);
    return ok;
}

void test_run_ws_client_contract(void)
{
    ESP_LOGW(TAG, "TEST_WS_CLIENT_CONTRACT: START");

    bool ok = true;
    ok = test_session_start_ack_frame() && ok;
    ok = test_turn_text_and_done_frames() && ok;
    ok = test_session_close_frame_waits_for_ai_service_decision() && ok;
    ok = test_stream_data_frame() && ok;
    ok = test_stream_data_buffer_too_small() && ok;
    ok = test_unknown_text_message_is_protocol_error() && ok;
    ok = test_control_messages_include_trace_id() && ok;
    ok = test_session_start_ack_rejects_non_device_audio_profile() && ok;
    ok = test_unsupported_frame_is_protocol_error() && ok;

    if (ok) {
        ESP_LOGW(TAG, "TEST_WS_CLIENT_CONTRACT: PASS");
    } else {
        ESP_LOGE(TAG, "TEST_WS_CLIENT_CONTRACT: FAIL");
    }
}

#endif
