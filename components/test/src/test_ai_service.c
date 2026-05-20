#include "test.h"

#if TEST_AI_SERVICE_SMOKE_ENABLED

#include <stdbool.h>

#include "ai_service.h"
#include "audio_service.h"
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "test_service_common.h"

#ifndef TEST_AI_SERVICE_SMOKE_URI
#define TEST_AI_SERVICE_SMOKE_URI "ws://192.168.1.2:8765"
#endif

#ifndef TEST_AI_SERVICE_SMOKE_DEVICE_ID
#define TEST_AI_SERVICE_SMOKE_DEVICE_ID "device_aabbccddeeff"
#endif

static const char *TAG = "test_ai_service";

#define TEST_AI_SERVICE_NETWORK_TIMEOUT_MS 20000
#define TEST_AI_SERVICE_TIMEOUT_MS         45000
#define TEST_AI_SERVICE_POLL_MS            250

static volatile int s_ai_events;
static volatile bool s_ai_idle_seen;
static volatile bool s_ai_listening_seen;
static volatile bool s_ai_error_seen;

static void test_ai_service_on_event(ai_service_event_t event, void *ctx)
{
    (void)ctx;
    ai_service_snapshot_t snapshot = {0};
    ai_service_get_snapshot(&snapshot);

    s_ai_events++;
    if (event == AI_SERVICE_EVENT_IDLE) {
        s_ai_idle_seen = true;
    } else if (event == AI_SERVICE_EVENT_LISTENING) {
        s_ai_listening_seen = true;
    } else if (event == AI_SERVICE_EVENT_ERROR) {
        s_ai_error_seen = true;
    }

    ESP_LOGW(TAG,
             "TEST_AI_SERVICE_EVENT: event=%d state=%d session_open=%d err=%s msg=%s events=%d",
             event,
             snapshot.state,
             snapshot.session_open ? 1 : 0,
             esp_err_to_name(snapshot.last_error),
             snapshot.last_message,
             (int)s_ai_events);
}

void test_run_ai_service_smoke(void)
{
    ESP_LOGW(TAG, "TEST_AI_SERVICE: START uri=%s", TEST_AI_SERVICE_SMOKE_URI);

    esp_err_t ret = test_board_init_buses(true, true);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "TEST_AI_SERVICE_BSP_BUS: FAIL err=%s", esp_err_to_name(ret));
        ESP_LOGE(TAG, "TEST_AI_SERVICE: FAIL");
        return;
    }
    ESP_LOGW(TAG, "TEST_AI_SERVICE_BSP_BUS: PASS");

    ret = audio_service_init();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "TEST_AI_SERVICE_AUDIO_INIT: FAIL err=%s", esp_err_to_name(ret));
        ESP_LOGE(TAG, "TEST_AI_SERVICE: FAIL");
        return;
    }
    ESP_LOGW(TAG, "TEST_AI_SERVICE_AUDIO_INIT: PASS");

    ret = test_network_start_and_wait_connected(TAG,
                                                "TEST_AI_SERVICE_NETWORK",
                                                TEST_AI_SERVICE_NETWORK_TIMEOUT_MS);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "TEST_AI_SERVICE: FAIL network err=%s", esp_err_to_name(ret));
        return;
    }

    ai_service_config_t config;
    ai_service_config_init_defaults(&config);
    config.cloud_uri = TEST_AI_SERVICE_SMOKE_URI;
    config.device_id = TEST_AI_SERVICE_SMOKE_DEVICE_ID;
    config.recv_watchdog_timeout_ms = TEST_AI_SERVICE_TIMEOUT_MS;
    config.event_cb = test_ai_service_on_event;

    ret = ai_service_init(&config);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "TEST_AI_SERVICE_INIT: FAIL err=%s", esp_err_to_name(ret));
        ESP_LOGE(TAG, "TEST_AI_SERVICE: FAIL");
        return;
    }
    ESP_LOGW(TAG, "TEST_AI_SERVICE_INIT: PASS");

    ret = ai_service_start();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "TEST_AI_SERVICE_START: FAIL err=%s", esp_err_to_name(ret));
        ESP_LOGE(TAG, "TEST_AI_SERVICE: FAIL");
        return;
    }
    ESP_LOGW(TAG, "TEST_AI_SERVICE_START: PASS");

    ret = ai_service_set_enabled(true);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "TEST_AI_SERVICE_ENABLE: FAIL err=%s", esp_err_to_name(ret));
        ESP_LOGE(TAG, "TEST_AI_SERVICE: FAIL");
        return;
    }
    ESP_LOGW(TAG, "TEST_AI_SERVICE_ENABLE: PASS");

    ret = ai_service_start_session();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "TEST_AI_SERVICE_ACTIVATE: FAIL err=%s", esp_err_to_name(ret));
        ESP_LOGE(TAG, "TEST_AI_SERVICE: FAIL");
        return;
    }
    ESP_LOGW(TAG, "TEST_AI_SERVICE_ACTIVATE: PASS");

    const int loops = TEST_AI_SERVICE_TIMEOUT_MS / TEST_AI_SERVICE_POLL_MS;
    for (int i = 0; i < loops; ++i) {
        ai_service_snapshot_t snapshot = {0};
        ai_service_get_snapshot(&snapshot);
        if (s_ai_error_seen || snapshot.state == AI_SERVICE_STATE_ERROR) {
            ESP_LOGE(TAG,
                     "TEST_AI_SERVICE: FAIL state=%d err=%s msg=%s",
                     snapshot.state,
                     esp_err_to_name(snapshot.last_error),
                     snapshot.last_message);
            return;
        }
        /*
         * Require LISTENING so this smoke proves cloud handshake
         * and wake greeting completion, not just command queue acceptance.
         */
        if (snapshot.session_open &&
            (snapshot.state == AI_SERVICE_STATE_LISTENING || s_ai_listening_seen)) {
            ESP_LOGW(TAG,
                     "TEST_AI_SERVICE: PASS state=%d session_open=%d events=%d msg=%s",
                     snapshot.state,
                     snapshot.session_open ? 1 : 0,
                     (int)s_ai_events,
                     snapshot.last_message);
            return;
        }
        vTaskDelay(pdMS_TO_TICKS(TEST_AI_SERVICE_POLL_MS));
    }

    ai_service_snapshot_t snapshot = {0};
    ai_service_get_snapshot(&snapshot);
    ESP_LOGE(TAG,
             "TEST_AI_SERVICE: FAIL timeout state=%d session_open=%d err=%s msg=%s events=%d",
             snapshot.state,
             snapshot.session_open ? 1 : 0,
             esp_err_to_name(snapshot.last_error),
             snapshot.last_message,
             (int)s_ai_events);
}

#endif
