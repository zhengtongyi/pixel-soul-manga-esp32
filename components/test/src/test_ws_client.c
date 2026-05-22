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
        s_ws_result.type != WS_CLIENT_RESULT_CONNECT_ACK ||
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
             "TEST_WS_CLIENT_CONNECT: PASS device_id=%s input_sr=%lu output_sr=%lu",
             s_ws_result.device_id,
             (unsigned long)s_ws_result.input_audio_config.sample_rate,
             (unsigned long)s_ws_result.output_audio_config.sample_rate);

    ret = ws_client_send_hello(client, "sess_smoke_ws", false);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "TEST_WS_CLIENT_HELLO_SEND: FAIL err=%s", esp_err_to_name(ret));
        ws_client_destroy(client);
        ESP_LOGE(TAG, "TEST_WS_CLIENT: FAIL");
        return;
    }
    ESP_LOGW(TAG, "TEST_WS_CLIENT_HELLO_SEND: PASS");

    bool hello_seen = false;
    for (int i = 0; i < 20 && !hello_seen; ++i) {
        ret = ws_client_recv_next(client, &s_ws_result);
        if (ret != ESP_OK) {
            ESP_LOGE(TAG,
                     "TEST_WS_CLIENT_RECV: FAIL err=%s type=%d",
                     esp_err_to_name(ret),
                     s_ws_result.type);
            break;
        }
        ESP_LOGI(TAG,
                 "TEST_WS_CLIENT_RECV: type=%d event=%s session=%s",
                 s_ws_result.type,
                 s_ws_result.event,
                 s_ws_result.session_id);
        if (s_ws_result.type == WS_CLIENT_RESULT_STREAM_DATA) {
            ESP_LOGI(TAG,
                     "TEST_WS_CLIENT_STREAM_DATA: bytes=%u",
                     (unsigned)s_ws_result.pcm_len);
            continue;
        }
        if (s_ws_result.type == WS_CLIENT_RESULT_HELLO_ACK &&
            strcmp(s_ws_result.session_id, "sess_smoke_ws") == 0) {
            hello_seen = true;
        }
    }

    (void)ws_client_end_session(client, "sess_smoke_ws", NULL);
    ws_client_destroy(client);

    if (hello_seen) {
        ESP_LOGW(TAG, "TEST_WS_CLIENT: PASS");
    } else {
        ESP_LOGE(TAG, "TEST_WS_CLIENT: FAIL hello_ack_missing");
    }
}

#endif
