#include "test.h"

#if TEST_SR_SERVICE_SMOKE_ENABLED || TEST_SR_WAKE_RINGBUF_ENABLED

#include <stdbool.h>

#include "audio_service.h"
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "ringbuf.h"
#include "sr_service.h"
#include "../../../../test/src/test_service_common.h"

static const char *TAG = "test_sr_service";

#define TEST_SR_SERVICE_TIMEOUT_MS       5000
#define TEST_SR_WAKE_RINGBUF_TIMEOUT_MS  45000
#define TEST_SR_SERVICE_POLL_MS          250
#define TEST_SR_RINGBUF_BLOCK_SIZE       1024
#define TEST_SR_RINGBUF_BLOCKS           32

static volatile int s_sr_events;

static void test_sr_service_on_event(sr_service_event_t event, void *ctx)
{
    (void)ctx;
    s_sr_events++;
    ESP_LOGW(TAG, "TEST_SR_SERVICE_EVENT: event=%d count=%d", event, (int)s_sr_events);
}

static esp_err_t test_sr_service_start_audio(void)
{
    esp_err_t ret = test_board_init_buses(true, true);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "TEST_SR_SERVICE_BSP_BUS: FAIL err=%s", esp_err_to_name(ret));
        return ret;
    }
    ESP_LOGW(TAG, "TEST_SR_SERVICE_BSP_BUS: PASS");

    ret = audio_service_init();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "TEST_SR_SERVICE_AUDIO_INIT: FAIL err=%s", esp_err_to_name(ret));
        return ret;
    }
    ESP_LOGW(TAG, "TEST_SR_SERVICE_AUDIO_INIT: PASS");
    return ESP_OK;
}

#if TEST_SR_SERVICE_SMOKE_ENABLED
void test_run_sr_service_smoke(void)
{
    ESP_LOGW(TAG, "TEST_SR_SERVICE: START");

    if (test_sr_service_start_audio() != ESP_OK) {
        ESP_LOGE(TAG, "TEST_SR_SERVICE: FAIL");
        return;
    }

    sr_service_config_t config;
    sr_service_config_init_defaults(&config);
    config.enable_wake_word = true;

    esp_err_t ret = sr_service_start(&config, test_sr_service_on_event, NULL);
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
            snapshot.last_error == ESP_OK &&
            audio_service_is_input_active()) {
            ESP_LOGW(TAG,
                     "TEST_SR_SERVICE: PASS state=%d wake=%d input=%d rms=%lu peak=%d events=%d",
                     snapshot.state,
                     snapshot.wake_ready ? 1 : 0,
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
             "TEST_SR_SERVICE: FAIL state=%d wake=%d err=%s input=%d events=%d",
             snapshot.state,
             snapshot.wake_ready ? 1 : 0,
             esp_err_to_name(snapshot.last_error),
             audio_service_is_input_active() ? 1 : 0,
             (int)s_sr_events);
    (void)sr_service_stop();
}
#endif

#if TEST_SR_WAKE_RINGBUF_ENABLED
void test_run_sr_wake_ringbuf(void)
{
    ESP_LOGW(TAG, "TEST_SR_WAKE_RINGBUF: START");

    if (test_sr_service_start_audio() != ESP_OK) {
        ESP_LOGE(TAG, "TEST_SR_WAKE_RINGBUF: FAIL");
        return;
    }

    ringbuf_handle_t audio_tx_ringbuf = rb_create(TEST_SR_RINGBUF_BLOCK_SIZE, TEST_SR_RINGBUF_BLOCKS);
    if (audio_tx_ringbuf == NULL) {
        ESP_LOGE(TAG, "TEST_SR_WAKE_RINGBUF_ALLOC: FAIL");
        ESP_LOGE(TAG, "TEST_SR_WAKE_RINGBUF: FAIL");
        return;
    }

    sr_service_config_t config;
    sr_service_config_init_defaults(&config);
    config.enable_wake_word = true;
    config.audio_tx_ringbuf = audio_tx_ringbuf;

    esp_err_t ret = sr_service_start(&config, test_sr_service_on_event, NULL);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "TEST_SR_WAKE_RINGBUF_START: FAIL err=%s", esp_err_to_name(ret));
        ESP_LOGE(TAG, "TEST_SR_WAKE_RINGBUF: FAIL");
        (void)rb_destroy(audio_tx_ringbuf);
        return;
    }

    if (rb_bytes_filled(audio_tx_ringbuf) != 0) {
        ESP_LOGE(TAG, "TEST_SR_WAKE_RINGBUF_BEFORE_WAKE_EMPTY: FAIL filled=%d", rb_bytes_filled(audio_tx_ringbuf));
        ESP_LOGE(TAG, "TEST_SR_WAKE_RINGBUF: FAIL");
        (void)sr_service_stop();
        (void)rb_destroy(audio_tx_ringbuf);
        return;
    }
    ESP_LOGW(TAG, "TEST_SR_WAKE_RINGBUF_BEFORE_WAKE_EMPTY: PASS");
    ESP_LOGW(TAG, "TEST_SR_WAKE_RINGBUF_PROMPT: say wake word, then keep speaking test speech");

    const int loops = TEST_SR_WAKE_RINGBUF_TIMEOUT_MS / TEST_SR_SERVICE_POLL_MS;
    for (int i = 0; i < loops; ++i) {
        int filled = rb_bytes_filled(audio_tx_ringbuf);
        sr_service_snapshot_t snapshot = sr_service_get_snapshot();
        if (s_sr_events > 0 && filled > 0) {
            ESP_LOGW(TAG,
                     "TEST_SR_WAKE_RINGBUF: PASS events=%d filled=%d state=%d rms=%lu peak=%d vad_gate=speech",
                     (int)s_sr_events,
                     filled,
                     snapshot.state,
                     (unsigned long)snapshot.rms,
                     (int)snapshot.peak);
            (void)sr_service_stop();
            (void)rb_destroy(audio_tx_ringbuf);
            return;
        }
        vTaskDelay(pdMS_TO_TICKS(TEST_SR_SERVICE_POLL_MS));
    }

    sr_service_snapshot_t snapshot = sr_service_get_snapshot();
    ESP_LOGE(TAG,
             "TEST_SR_WAKE_RINGBUF: FAIL events=%d filled=%d state=%d err=%s",
             (int)s_sr_events,
             rb_bytes_filled(audio_tx_ringbuf),
             snapshot.state,
             esp_err_to_name(snapshot.last_error));
    (void)sr_service_stop();
    (void)rb_destroy(audio_tx_ringbuf);
}
#endif

#endif
