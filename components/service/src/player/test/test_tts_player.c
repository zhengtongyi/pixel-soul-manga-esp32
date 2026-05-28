#include "test.h"

#if TEST_TTS_PLAYER_T01_ENABLED || TEST_TTS_PLAYER_T02_ENABLED

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "audio_service.h"
#include "bsp_board.h"
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "ringbuf.h"
#include "tts_player.h"
#include "../../../../test/src/test_service_common.h"

static const char *TAG = "test_tts_player";

#define TEST_TTS_PLAYER_RINGBUF_BLOCK_SIZE 1024
#define TEST_TTS_PLAYER_RINGBUF_BLOCKS     64
#define TEST_TTS_PLAYER_TONE_HZ            440.0f
#define TEST_TTS_PLAYER_TONE_GAIN          3000.0f
#define TEST_TTS_PLAYER_TWO_PI             6.28318530717958647692f
#define TEST_TTS_PLAYER_WAIT_MS            500

static int16_t s_tts_test_pcm[AUDIO_SERVICE_DEFAULT_FRAME_SAMPLES];

static void fill_tone(int16_t *buffer, size_t samples)
{
    float phase = 0.0f;
    const float step = TEST_TTS_PLAYER_TWO_PI * TEST_TTS_PLAYER_TONE_HZ /
                       (float)AUDIO_SERVICE_DEFAULT_SAMPLE_RATE_HZ;

    for (size_t i = 0; i < samples; ++i) {
        buffer[i] = (int16_t)(sinf(phase) * TEST_TTS_PLAYER_TONE_GAIN);
        phase += step;
        if (phase >= TEST_TTS_PLAYER_TWO_PI) {
            phase -= TEST_TTS_PLAYER_TWO_PI;
        }
    }
}

static esp_err_t start_board_audio(void)
{
    esp_err_t ret = test_board_init_buses(true, true);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "TEST_TTS_PLAYER_BSP_BUS: FAIL err=%s", esp_err_to_name(ret));
        return ret;
    }

    ret = audio_service_init();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "TEST_TTS_PLAYER_AUDIO_INIT: FAIL err=%s", esp_err_to_name(ret));
        return ret;
    }
    return ESP_OK;
}

static void fill_default_config(tts_player_config_t *config, ringbuf_handle_t audio_rx_ringbuf)
{
    tts_player_config_init_defaults(config);
    config->audio_rx_ringbuf = audio_rx_ringbuf;
}

#if TEST_TTS_PLAYER_T01_ENABLED
void test_run_tts_player_t01(void)
{
    ESP_LOGW(TAG, "TEST_TTS_PLAYER_T01: START");

    if (start_board_audio() != ESP_OK) {
        ESP_LOGE(TAG, "TEST_TTS_PLAYER_T01: FAIL");
        return;
    }

    ringbuf_handle_t audio_rx_ringbuf = rb_create(TEST_TTS_PLAYER_RINGBUF_BLOCK_SIZE,
                                                  TEST_TTS_PLAYER_RINGBUF_BLOCKS);
    if (audio_rx_ringbuf == NULL) {
        ESP_LOGE(TAG, "TEST_TTS_PLAYER_T01_RB_CREATE: FAIL");
        return;
    }

    tts_player_config_t config;
    fill_default_config(&config, audio_rx_ringbuf);

    tts_player_t *player = NULL;
    esp_err_t ret = tts_player_create(&player, &config);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "TEST_TTS_PLAYER_T01_CREATE: FAIL err=%s", esp_err_to_name(ret));
        (void)rb_destroy(audio_rx_ringbuf);
        return;
    }

    ret = tts_player_start(player);
    if (ret != ESP_OK || !audio_service_is_output_active()) {
        ESP_LOGE(TAG, "TEST_TTS_PLAYER_T01_START: FAIL err=%s output=%d",
                 esp_err_to_name(ret),
                 audio_service_is_output_active() ? 1 : 0);
        tts_player_destroy(player);
        (void)rb_destroy(audio_rx_ringbuf);
        return;
    }

    fill_tone(s_tts_test_pcm, AUDIO_SERVICE_DEFAULT_FRAME_SAMPLES);
    int written = rb_write(audio_rx_ringbuf,
                           (char *)s_tts_test_pcm,
                           sizeof(s_tts_test_pcm),
                           pdMS_TO_TICKS(TEST_TTS_PLAYER_WAIT_MS));
    if (written != (int)sizeof(s_tts_test_pcm)) {
        ESP_LOGE(TAG, "TEST_TTS_PLAYER_T01_RB_WRITE: FAIL written=%d", written);
        (void)tts_player_stop(player);
        tts_player_destroy(player);
        (void)rb_destroy(audio_rx_ringbuf);
        return;
    }

    vTaskDelay(pdMS_TO_TICKS(TEST_TTS_PLAYER_WAIT_MS));

    ret = tts_player_stop(player);
    if (ret != ESP_OK || audio_service_is_output_active()) {
        ESP_LOGE(TAG, "TEST_TTS_PLAYER_T01_STOP: FAIL err=%s output=%d",
                 esp_err_to_name(ret),
                 audio_service_is_output_active() ? 1 : 0);
        tts_player_destroy(player);
        (void)rb_destroy(audio_rx_ringbuf);
        return;
    }

    ESP_LOGW(TAG, "TEST_TTS_PLAYER_T01: PASS");
    tts_player_destroy(player);
    (void)rb_destroy(audio_rx_ringbuf);
}
#endif

#if TEST_TTS_PLAYER_T02_ENABLED
void test_run_tts_player_t02(void)
{
    ESP_LOGW(TAG, "TEST_TTS_PLAYER_T02: START");

    if (start_board_audio() != ESP_OK) {
        ESP_LOGE(TAG, "TEST_TTS_PLAYER_T02: FAIL");
        return;
    }

    ringbuf_handle_t audio_rx_ringbuf = rb_create(TEST_TTS_PLAYER_RINGBUF_BLOCK_SIZE,
                                                  TEST_TTS_PLAYER_RINGBUF_BLOCKS);
    if (audio_rx_ringbuf == NULL) {
        ESP_LOGE(TAG, "TEST_TTS_PLAYER_T02_RB_CREATE: FAIL");
        return;
    }

    tts_player_config_t config;
    fill_default_config(&config, audio_rx_ringbuf);

    tts_player_t *player = NULL;
    esp_err_t ret = tts_player_create(&player, &config);
    if (ret != ESP_OK || tts_player_start(player) != ESP_OK) {
        ESP_LOGE(TAG, "TEST_TTS_PLAYER_T02_START: FAIL err=%s", esp_err_to_name(ret));
        tts_player_destroy(player);
        (void)rb_destroy(audio_rx_ringbuf);
        return;
    }

    fill_tone(s_tts_test_pcm, AUDIO_SERVICE_DEFAULT_FRAME_SAMPLES);
    for (int i = 0; i < 32; ++i) {
        int written = rb_write(audio_rx_ringbuf,
                               (char *)s_tts_test_pcm,
                               sizeof(s_tts_test_pcm),
                               pdMS_TO_TICKS(TEST_TTS_PLAYER_WAIT_MS));
        if (written != (int)sizeof(s_tts_test_pcm)) {
            ESP_LOGE(TAG, "TEST_TTS_PLAYER_T02_RB_WRITE: FAIL round=%d written=%d", i, written);
            (void)tts_player_stop(player);
            tts_player_destroy(player);
            (void)rb_destroy(audio_rx_ringbuf);
            return;
        }
    }

    int filled_before = rb_bytes_filled(audio_rx_ringbuf);
    ret = tts_player_clear(player);
    int filled_after = rb_bytes_filled(audio_rx_ringbuf);
    if (ret != ESP_OK || filled_before <= 0 || filled_after != 0 || !audio_service_is_output_active()) {
        ESP_LOGE(TAG,
                 "TEST_TTS_PLAYER_T02_CLEAR: FAIL err=%s before=%d after=%d output=%d",
                 esp_err_to_name(ret),
                 filled_before,
                 filled_after,
                 audio_service_is_output_active() ? 1 : 0);
        (void)tts_player_stop(player);
        tts_player_destroy(player);
        (void)rb_destroy(audio_rx_ringbuf);
        return;
    }

    ret = tts_player_stop(player);
    if (ret != ESP_OK || audio_service_is_output_active()) {
        ESP_LOGE(TAG,
                 "TEST_TTS_PLAYER_T02_STOP: FAIL err=%s output=%d",
                 esp_err_to_name(ret),
                 audio_service_is_output_active() ? 1 : 0);
        tts_player_destroy(player);
        (void)rb_destroy(audio_rx_ringbuf);
        return;
    }

    ESP_LOGW(TAG, "TEST_TTS_PLAYER_T02: PASS before=%d", filled_before);
    tts_player_destroy(player);
    (void)rb_destroy(audio_rx_ringbuf);
}
#endif

#endif
