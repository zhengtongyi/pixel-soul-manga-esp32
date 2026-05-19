#include "test.h"

#if TEST_SR_SERVICE_SMOKE_ENABLED

#include <stdbool.h>

#include "audio_service.h"
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sr_service.h"
#include "test_service_common.h"

static const char *TAG = "test_sr_service";

#define TEST_SR_SERVICE_TIMEOUT_MS 5000
#define TEST_SR_SERVICE_POLL_MS    250

static volatile int s_sr_events;

static void test_sr_service_on_event(sr_service_event_t event, void *ctx)
{
    (void)ctx;
    s_sr_events++;
    ESP_LOGW(TAG, "TEST_SR_SERVICE_EVENT: event=%d count=%d", event, (int)s_sr_events);
}

void test_run_sr_service_smoke(void)
{
    ESP_LOGW(TAG, "TEST_SR_SERVICE: START");

    esp_err_t ret = test_board_init_buses(true, true);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "TEST_SR_SERVICE_BSP_BUS: FAIL err=%s", esp_err_to_name(ret));
        ESP_LOGE(TAG, "TEST_SR_SERVICE: FAIL");
        return;
    }
    ESP_LOGW(TAG, "TEST_SR_SERVICE_BSP_BUS: PASS");

    ret = audio_service_init();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "TEST_SR_SERVICE_AUDIO_INIT: FAIL err=%s", esp_err_to_name(ret));
        ESP_LOGE(TAG, "TEST_SR_SERVICE: FAIL");
        return;
    }
    ESP_LOGW(TAG, "TEST_SR_SERVICE_AUDIO_INIT: PASS");

    sr_service_config_t config;
    sr_service_config_init_defaults(&config);
    config.enable_wake_word = true;
    config.enable_vad = true;

    ret = sr_service_start(&config, test_sr_service_on_event, NULL);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "TEST_SR_SERVICE_START: FAIL err=%s", esp_err_to_name(ret));
        ESP_LOGE(TAG, "TEST_SR_SERVICE: FAIL");
        return;
    }
    ESP_LOGW(TAG, "TEST_SR_SERVICE_START: PASS");

    const int loops = TEST_SR_SERVICE_TIMEOUT_MS / TEST_SR_SERVICE_POLL_MS;
    for (int i = 0; i < loops; ++i) {
        sr_service_snapshot_t snapshot = sr_service_get_snapshot();
        if (snapshot.state == SR_SERVICE_STATE_LISTENING &&
            snapshot.wake_ready &&
            snapshot.vad_ready &&
            snapshot.last_error == ESP_OK &&
            audio_service_is_input_active()) {
            ESP_LOGW(TAG,
                     "TEST_SR_SERVICE: PASS state=%d wake=%d vad=%d input=%d rms=%lu peak=%d events=%d",
                     snapshot.state,
                     snapshot.wake_ready ? 1 : 0,
                     snapshot.vad_ready ? 1 : 0,
                     audio_service_is_input_active() ? 1 : 0,
                     (unsigned long)snapshot.rms,
                     (int)snapshot.peak,
                     (int)s_sr_events);
            (void)sr_service_stop();
            return;
        }
        vTaskDelay(pdMS_TO_TICKS(TEST_SR_SERVICE_POLL_MS));
    }

    sr_service_snapshot_t snapshot = sr_service_get_snapshot();
    ESP_LOGE(TAG,
             "TEST_SR_SERVICE: FAIL state=%d wake=%d vad=%d err=%s input=%d events=%d",
             snapshot.state,
             snapshot.wake_ready ? 1 : 0,
             snapshot.vad_ready ? 1 : 0,
             esp_err_to_name(snapshot.last_error),
             audio_service_is_input_active() ? 1 : 0,
             (int)s_sr_events);
    (void)sr_service_stop();
}

#endif
