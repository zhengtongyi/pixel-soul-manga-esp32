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

static bool test_audio_chunk_rollback_path_still_pairs_binary(void)
{
    static const char audio_chunk[] =
        "{\"type\":\"audio_chunk\",\"session_id\":\"sess_test\",\"turn_id\":\"turn_test\","
        "\"kind\":\"tts\",\"text\":\"rollback reply\",\"chunk_index\":1,"
        "\"audio_format\":\"pcm_s16le\",\"sample_rate\":16000,"
        "\"channels\":1,\"bits_per_sample\":16,\"duration_ms\":10,\"bytes_len\":4}";
    static const uint8_t pcm[] = {0x10, 0x20, 0x30, 0x40};
    const ws_client_test_frame_t frames[] = {
        {
            .type = WS_CLIENT_TEST_FRAME_TEXT,
            .data = audio_chunk,
            .len = sizeof(audio_chunk) - 1,
        },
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

    ws_client_test_set_frames(client, frames, 2);
    esp_err_t ret = ws_client_recv_next_timeout(client, &result, 10);

    ok = expect_true("TEST_WS_CLIENT_CONTRACT_AUDIO_CHUNK_RET", ret == ESP_OK) && ok;
    ok = expect_true("TEST_WS_CLIENT_CONTRACT_AUDIO_CHUNK_TYPE",
                     result.type == WS_CLIENT_RESULT_AUDIO_CHUNK) && ok;
    ok = expect_true("TEST_WS_CLIENT_CONTRACT_AUDIO_CHUNK_IDS",
                     strcmp(result.session_id, "sess_test") == 0 &&
                     strcmp(result.turn_id, "turn_test") == 0) && ok;
    ok = expect_true("TEST_WS_CLIENT_CONTRACT_AUDIO_CHUNK_PCM",
                     result.pcm_len == sizeof(pcm) &&
                     result.bytes_len == sizeof(pcm) &&
                     result.pcm != NULL &&
                     memcmp(result.pcm, pcm, sizeof(pcm)) == 0) && ok;

    ws_client_destroy(client);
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
    ok = test_stream_data_frame() && ok;
    ok = test_stream_data_buffer_too_small() && ok;
    ok = test_audio_chunk_rollback_path_still_pairs_binary() && ok;
    ok = test_unsupported_frame_is_protocol_error() && ok;

    if (ok) {
        ESP_LOGW(TAG, "TEST_WS_CLIENT_CONTRACT: PASS");
    } else {
        ESP_LOGE(TAG, "TEST_WS_CLIENT_CONTRACT: FAIL");
    }
}

#endif
