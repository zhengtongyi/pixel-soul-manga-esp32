#include "test.h"

#if TEST_SR_SERVICE_SMOKE_ENABLED || TEST_SR_WAKE_RINGBUF_ENABLED || TEST_SR_TTS_ECHO_UPLOAD_ENABLED

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "audio_service.h"
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "ringbuf.h"
#include "sr_service.h"
#include "tts_player.h"
#include "../../../../test/src/test_service_common.h"

static const char *TAG = "test_sr_service";

#define TEST_SR_SERVICE_TIMEOUT_MS       5000
#define TEST_SR_WAKE_RINGBUF_TIMEOUT_MS  45000
#define TEST_SR_SERVICE_POLL_MS          250
#define TEST_SR_RINGBUF_BLOCK_SIZE       1024
#define TEST_SR_RINGBUF_BLOCKS           32
#define TEST_SR_TTS_ECHO_RINGBUF_BLOCKS  64
#define TEST_SR_TTS_ECHO_AFTER_MS        700U
#define TEST_SR_TTS_ECHO_POLL_MS         100U
#define TEST_SR_TTS_ECHO_FRAME_MS        32U
#ifndef TEST_SR_TTS_ECHO_VOLUME
#define TEST_SR_TTS_ECHO_VOLUME          60
#endif

static volatile int s_sr_events;
static volatile int s_sr_wake_events;
static volatile int s_sr_voice_start_events;
static volatile int s_sr_voice_end_events;

static void test_sr_service_on_event(sr_service_event_t event, void *ctx)
{
    (void)ctx;
    s_sr_events++;
    if (event == SR_SERVICE_EVENT_WAKE_WORD) {
        s_sr_wake_events++;
    } else if (event == SR_SERVICE_EVENT_VOICE_ACTIVITY_START) {
        s_sr_voice_start_events++;
    } else if (event == SR_SERVICE_EVENT_VOICE_ACTIVITY_END) {
        s_sr_voice_end_events++;
    }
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
        if (snapshot.state == SR_SERVICE_STATE_RUNNING &&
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
        if (s_sr_wake_events > 0 && !snapshot.audio_publish_enabled) {
            (void)sr_service_set_audio_publish_enabled(true);
        }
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

#if TEST_SR_TTS_ECHO_UPLOAD_ENABLED
typedef struct {
    const char *name;
    const int16_t *pcm;
    size_t pcm_samples;
    int volume;
} test_sr_tts_echo_sample_t;

static int16_t s_sr_tts_echo_pcm[AUDIO_SERVICE_DEFAULT_FRAME_SAMPLES];
static uint8_t s_sr_tts_echo_drain_buf[1024];

#include "test_sr_tts_echo_audio.inc"

static size_t test_sr_tts_echo_drain_tx(ringbuf_handle_t audio_tx_ringbuf)
{
    size_t total = 0;

    while (rb_bytes_filled(audio_tx_ringbuf) > 0) {
        int filled = rb_bytes_filled(audio_tx_ringbuf);
        int to_read = filled > (int)sizeof(s_sr_tts_echo_drain_buf) ?
            (int)sizeof(s_sr_tts_echo_drain_buf) : filled;
        int read = rb_read(audio_tx_ringbuf,
                           (char *)s_sr_tts_echo_drain_buf,
                           to_read,
                           0);
        if (read <= 0) {
            break;
        }
        total += (size_t)read;
    }

    return total;
}

static size_t test_sr_tts_echo_observe_tx(ringbuf_handle_t audio_tx_ringbuf,
                                          uint32_t duration_ms)
{
    size_t total = 0;
    uint32_t elapsed_ms = 0;

    while (elapsed_ms < duration_ms) {
        vTaskDelay(pdMS_TO_TICKS(TEST_SR_TTS_ECHO_POLL_MS));
        total += test_sr_tts_echo_drain_tx(audio_tx_ringbuf);
        elapsed_ms += TEST_SR_TTS_ECHO_POLL_MS;
    }

    return total;
}

static size_t test_sr_tts_echo_play_sample(ringbuf_handle_t audio_rx_ringbuf,
                                           ringbuf_handle_t audio_tx_ringbuf,
                                           tts_player_t *player,
                                           const test_sr_tts_echo_sample_t *sample)
{
    const size_t frame_samples = AUDIO_SERVICE_DEFAULT_FRAME_SAMPLES;
    const size_t frame_bytes = sizeof(s_sr_tts_echo_pcm);
    const int playback_volume = TEST_SR_TTS_ECHO_VOLUME;
    uint32_t last_log_ms = 0;
    size_t offset_samples = 0;
    size_t upload_bytes = 0;
    int start_voice = s_sr_voice_start_events;
    int end_voice = s_sr_voice_end_events;

    ESP_LOGW(TAG,
             "TEST_SR_TTS_ECHO_SAMPLE %s START volume=%d duration_ms=%u",
             sample->name,
             playback_volume,
             (unsigned)(sample->pcm_samples * 1000U / AUDIO_SERVICE_DEFAULT_SAMPLE_RATE_HZ));
    (void)rb_reset(audio_tx_ringbuf);
    (void)tts_player_set_volume(player, playback_volume);

    while (offset_samples < sample->pcm_samples) {
        size_t remaining = sample->pcm_samples - offset_samples;
        size_t copy_samples = remaining < frame_samples ? remaining : frame_samples;
        memset(s_sr_tts_echo_pcm, 0, frame_bytes);
        memcpy(s_sr_tts_echo_pcm,
               sample->pcm + offset_samples,
               copy_samples * sizeof(sample->pcm[0]));
        int written = rb_write(audio_rx_ringbuf,
                               (char *)s_sr_tts_echo_pcm,
                               (int)frame_bytes,
                               pdMS_TO_TICKS(500));
        if (written != (int)frame_bytes) {
            ESP_LOGE(TAG,
                     "TEST_SR_TTS_ECHO_SAMPLE %s WRITE_FAIL written=%d",
                     sample->name,
                     written);
            break;
        }

        vTaskDelay(pdMS_TO_TICKS(TEST_SR_TTS_ECHO_FRAME_MS));
        upload_bytes += test_sr_tts_echo_drain_tx(audio_tx_ringbuf);
        offset_samples += copy_samples;

        uint32_t elapsed_ms = (uint32_t)(offset_samples * 1000U /
                                         AUDIO_SERVICE_DEFAULT_SAMPLE_RATE_HZ);
        if (elapsed_ms - last_log_ms >= 500U) {
            sr_service_snapshot_t snap = sr_service_get_snapshot();
            ESP_LOGI(TAG,
                     "TEST_SR_TTS_ECHO_SAMPLE %s PROGRESS ms=%u upload_bytes=%u rms=%u peak=%d output=%d voice_start=%d voice_end=%d",
                     sample->name,
                     (unsigned)elapsed_ms,
                     (unsigned)upload_bytes,
                     (unsigned)snap.rms,
                     (int)snap.peak,
                     audio_service_is_output_active() ? 1 : 0,
                     (int)(s_sr_voice_start_events - start_voice),
                     (int)(s_sr_voice_end_events - end_voice));
            last_log_ms = elapsed_ms;
        }
    }

    upload_bytes += test_sr_tts_echo_observe_tx(audio_tx_ringbuf,
                                                TEST_SR_TTS_ECHO_AFTER_MS);

    sr_service_snapshot_t snap = sr_service_get_snapshot();
    ESP_LOGW(TAG,
             "TEST_SR_TTS_ECHO_SAMPLE %s RESULT echo_upload=%d upload_bytes=%u rms=%u peak=%d voice_start=%d voice_end=%d",
             sample->name,
             upload_bytes > 0 ? 1 : 0,
             (unsigned)upload_bytes,
             (unsigned)snap.rms,
             (int)snap.peak,
             (int)(s_sr_voice_start_events - start_voice),
             (int)(s_sr_voice_end_events - end_voice));
    return upload_bytes;
}

void test_run_sr_tts_echo_upload(void)
{
    ESP_LOGW(TAG, "TEST_SR_TTS_ECHO: START device_side_only=1");
    s_sr_events = 0;
    s_sr_wake_events = 0;
    s_sr_voice_start_events = 0;
    s_sr_voice_end_events = 0;

    if (test_sr_service_start_audio() != ESP_OK) {
        ESP_LOGE(TAG, "TEST_SR_TTS_ECHO: FAIL");
        return;
    }

    ringbuf_handle_t audio_tx_ringbuf = rb_create(TEST_SR_RINGBUF_BLOCK_SIZE,
                                                  TEST_SR_RINGBUF_BLOCKS);
    ringbuf_handle_t audio_rx_ringbuf = rb_create(TEST_SR_RINGBUF_BLOCK_SIZE,
                                                  TEST_SR_TTS_ECHO_RINGBUF_BLOCKS);
    if (audio_tx_ringbuf == NULL || audio_rx_ringbuf == NULL) {
        ESP_LOGE(TAG, "TEST_SR_TTS_ECHO_RB_CREATE: FAIL");
        (void)rb_destroy(audio_tx_ringbuf);
        (void)rb_destroy(audio_rx_ringbuf);
        return;
    }

    sr_service_config_t sr_config;
    sr_service_config_init_defaults(&sr_config);
    sr_config.enable_wake_word = true;
    sr_config.start_active = true;
    sr_config.audio_tx_ringbuf = audio_tx_ringbuf;

    esp_err_t ret = sr_service_start(&sr_config, test_sr_service_on_event, NULL);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "TEST_SR_TTS_ECHO_SR_START: FAIL err=%s", esp_err_to_name(ret));
        (void)rb_destroy(audio_tx_ringbuf);
        (void)rb_destroy(audio_rx_ringbuf);
        return;
    }

    ret = sr_service_test_feed_wake();
    if (ret == ESP_OK) {
        ret = sr_service_set_audio_publish_enabled(true);
    }
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "TEST_SR_TTS_ECHO_SR_PUBLISH: FAIL err=%s", esp_err_to_name(ret));
        (void)sr_service_stop();
        (void)rb_destroy(audio_tx_ringbuf);
        (void)rb_destroy(audio_rx_ringbuf);
        return;
    }

    tts_player_config_t tts_config;
    tts_player_config_init_defaults(&tts_config);
    tts_config.audio_rx_ringbuf = audio_rx_ringbuf;

    tts_player_t *player = NULL;
    ret = tts_player_create(&player, &tts_config);
    if (ret != ESP_OK || tts_player_start(player) != ESP_OK) {
        ESP_LOGE(TAG, "TEST_SR_TTS_ECHO_TTS_START: FAIL err=%s", esp_err_to_name(ret));
        tts_player_destroy(player);
        (void)sr_service_stop();
        (void)rb_destroy(audio_tx_ringbuf);
        (void)rb_destroy(audio_rx_ringbuf);
        return;
    }

    size_t baseline_bytes = test_sr_tts_echo_observe_tx(audio_tx_ringbuf, 1500U);
    ESP_LOGW(TAG,
             "TEST_SR_TTS_ECHO_BASELINE no_tts_upload_bytes=%u output=%d",
             (unsigned)baseline_bytes,
             audio_service_is_output_active() ? 1 : 0);

    size_t total_upload_bytes = 0;
    size_t upload_samples = 0;
    for (size_t i = 0; i < sizeof(s_sr_tts_echo_samples) / sizeof(s_sr_tts_echo_samples[0]); ++i) {
        size_t sample_bytes = test_sr_tts_echo_play_sample(audio_rx_ringbuf,
                                                           audio_tx_ringbuf,
                                                           player,
                                                           &s_sr_tts_echo_samples[i]);
        total_upload_bytes += sample_bytes;
        if (sample_bytes > 0) {
            upload_samples++;
        }
        vTaskDelay(pdMS_TO_TICKS(500));
    }

    (void)tts_player_stop(player);
    tts_player_destroy(player);
    (void)sr_service_stop();

    ESP_LOGW(TAG,
             "TEST_SR_TTS_ECHO: PASS samples=%u echo_upload_samples=%u total_upload_bytes=%u baseline_bytes=%u voice_start=%d voice_end=%d",
             (unsigned)(sizeof(s_sr_tts_echo_samples) / sizeof(s_sr_tts_echo_samples[0])),
             (unsigned)upload_samples,
             (unsigned)total_upload_bytes,
             (unsigned)baseline_bytes,
             (int)s_sr_voice_start_events,
             (int)s_sr_voice_end_events);
    (void)rb_destroy(audio_tx_ringbuf);
    (void)rb_destroy(audio_rx_ringbuf);
}
#endif

#endif
