#include "test.h"

#if TEST_WS_CLIENT_SMOKE_ENABLED

#include <string.h>

#include "esp_err.h"
#include "esp_log.h"
#include "test_service_common.h"
#include "ws_client.h"

#ifndef TEST_WS_CLIENT_SMOKE_URI
#define TEST_WS_CLIENT_SMOKE_URI "ws://192.168.1.2:8765"
#endif

#ifndef TEST_WS_CLIENT_SMOKE_DEVICE_ID
#define TEST_WS_CLIENT_SMOKE_DEVICE_ID "device_aabbccddeeff"
#endif

static const char *TAG = "test_ws_client";

#define TEST_WS_CLIENT_NETWORK_TIMEOUT_MS 20000

/*
 * WsClient result buffers include protocol text fields. Keep them off the
 * ESP-IDF main task stack so this smoke can coexist with Wi-Fi init.
 */
static ws_client_config_t s_ws_config;
static ws_client_result_t s_ws_result;

void test_run_ws_client_smoke(void)
{
    ESP_LOGW(TAG, "TEST_WS_CLIENT: START uri=%s", TEST_WS_CLIENT_SMOKE_URI);

    esp_err_t ret = test_network_start_and_wait_connected(TAG,
                                                          "TEST_WS_CLIENT_NETWORK",
                                                          TEST_WS_CLIENT_NETWORK_TIMEOUT_MS);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "TEST_WS_CLIENT: FAIL network err=%s", esp_err_to_name(ret));
        return;
    }

    ws_client_config_init_defaults(&s_ws_config);
    s_ws_config.uri = TEST_WS_CLIENT_SMOKE_URI;
    s_ws_config.device_id = TEST_WS_CLIENT_SMOKE_DEVICE_ID;

    ws_client_t *client = NULL;
    ret = ws_client_create(&client, &s_ws_config);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "TEST_WS_CLIENT_CREATE: FAIL err=%s", esp_err_to_name(ret));
        ESP_LOGE(TAG, "TEST_WS_CLIENT: FAIL");
        return;
    }
    ESP_LOGW(TAG, "TEST_WS_CLIENT_CREATE: PASS");

    ret = ws_client_connect(client, &s_ws_result);
    if (ret != ESP_OK ||
        s_ws_result.type != WS_CLIENT_RESULT_SESSION_START_ACK ||
        !s_ws_result.accepted) {
        ESP_LOGE(TAG,
                 "TEST_WS_CLIENT_CONNECT: FAIL err=%s type=%d accepted=%d message=%s",
                 esp_err_to_name(ret),
                 s_ws_result.type,
                 s_ws_result.accepted ? 1 : 0,
                 s_ws_result.message);
        ws_client_destroy(client);
        ESP_LOGE(TAG, "TEST_WS_CLIENT: FAIL");
        return;
    }
    ESP_LOGW(TAG,
             "TEST_WS_CLIENT_CONNECT: PASS client_id=%s session=%s input_sr=%lu output_sr=%lu",
             s_ws_result.client_id,
             s_ws_result.session_id,
             (unsigned long)s_ws_result.input_audio_config.sample_rate,
             (unsigned long)s_ws_result.output_audio_config.sample_rate);

    char session_id[CLOUD_PROTOCOL_ID_MAX_LEN];
    strncpy(session_id, s_ws_result.session_id, sizeof(session_id) - 1);
    session_id[sizeof(session_id) - 1] = '\0';

    ret = ws_client_send_wake_start(client, session_id, "wake_word", true);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "TEST_WS_CLIENT_WAKE_SEND: FAIL err=%s", esp_err_to_name(ret));
        ws_client_destroy(client);
        ESP_LOGE(TAG, "TEST_WS_CLIENT: FAIL");
        return;
    }
    ESP_LOGW(TAG, "TEST_WS_CLIENT_WAKE_SEND: PASS");

    uint8_t pcm[320] = {0};
    ret = ws_client_send_binary_stream_chunk(client, pcm, sizeof(pcm));
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "TEST_WS_CLIENT_BINARY_SEND: FAIL err=%s", esp_err_to_name(ret));
        ws_client_destroy(client);
        ESP_LOGE(TAG, "TEST_WS_CLIENT: FAIL");
        return;
    }
    ESP_LOGW(TAG, "TEST_WS_CLIENT_BINARY_SEND: PASS");

    bool response_seen = false;
    for (int i = 0; i < 20 && !response_seen; ++i) {
        ret = ws_client_recv_next(client, &s_ws_result);
        if (ret != ESP_OK) {
            ESP_LOGE(TAG,
                     "TEST_WS_CLIENT_RECV: FAIL err=%s type=%d",
                     esp_err_to_name(ret),
                     s_ws_result.type);
            break;
        }
        ESP_LOGI(TAG,
                 "TEST_WS_CLIENT_RECV: type=%d session=%s turn=%s text=%s reason=%s",
                 s_ws_result.type,
                 s_ws_result.session_id,
                 s_ws_result.turn_id,
                 s_ws_result.text,
                 s_ws_result.reason);
        if (s_ws_result.type == WS_CLIENT_RESULT_TIMEOUT) {
            continue;
        }
        if (s_ws_result.type == WS_CLIENT_RESULT_STREAM_DATA) {
            ESP_LOGI(TAG,
                     "TEST_WS_CLIENT_STREAM_DATA: bytes=%u",
                     (unsigned)s_ws_result.pcm_len);
            response_seen = true;
        } else if (s_ws_result.type == WS_CLIENT_RESULT_TURN_NEW ||
                   s_ws_result.type == WS_CLIENT_RESULT_OUTPUT_TEXT ||
                   s_ws_result.type == WS_CLIENT_RESULT_TURN_DONE ||
                   s_ws_result.type == WS_CLIENT_RESULT_SESSION_CLOSE) {
            response_seen = true;
        }
    }

    if (ws_client_get_state(client) == WS_CLIENT_STATE_CONNECTED) {
        (void)ws_client_send_session_close(client, session_id, "client_request");
    }
    ws_client_destroy(client);

    if (response_seen) {
        ESP_LOGW(TAG, "TEST_WS_CLIENT: PASS");
    } else {
        ESP_LOGE(TAG, "TEST_WS_CLIENT: FAIL server_response_missing");
    }
}

#endif
