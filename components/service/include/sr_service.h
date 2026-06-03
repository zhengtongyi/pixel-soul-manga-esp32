#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "ringbuf.h"

#ifndef TEST_SR_TTS_ECHO_UPLOAD_ENABLED
#define TEST_SR_TTS_ECHO_UPLOAD_ENABLED 0
#endif

#ifndef TEST_WS1_SMOKE_ENABLED
#define TEST_WS1_SMOKE_ENABLED 0
#endif

#ifndef TEST_APP_KEY_INTERRUPT_SMOKE_ENABLED
#define TEST_APP_KEY_INTERRUPT_SMOKE_ENABLED 0
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define SR_SERVICE_MODEL_PARTITION_LABEL "model"
#define SR_SERVICE_WAKENET_MODEL_NAME    "wn9s_nihaoxiaozhi"
#define SR_SERVICE_SAMPLE_RATE_HZ        16000U
/* AFE fetch 输出给后续消费者的是单通道；实测 ES7210 TDM slot 为 M/R/M/N。 */
#define SR_SERVICE_CHANNEL_COUNT         1U
#define SR_SERVICE_INPUT_CHANNEL_COUNT   4U
#define SR_SERVICE_AFE_INPUT_FORMAT      "MRMN"
#define SR_SERVICE_BITS_PER_SAMPLE       16U
#define SR_SERVICE_FRAME_SAMPLES         512U
#define SR_SERVICE_WAKE_DEDUP_US         200000LL

typedef enum {
    SR_SERVICE_STATE_DISABLED = 0,
    SR_SERVICE_STATE_RUNNING,
    SR_SERVICE_STATE_PAUSED,
    SR_SERVICE_STATE_ERROR,
} sr_service_state_t;

typedef enum {
    SR_SERVICE_EVENT_WAKE_WORD = 0,
    SR_SERVICE_EVENT_ERROR,
    SR_SERVICE_EVENT_VOICE_ACTIVITY_START,
    SR_SERVICE_EVENT_VOICE_ACTIVITY_END,
} sr_service_event_t;

typedef struct {
    bool enable_wake_word;
    bool start_active;
    const char *model_partition_label;
    const char *wakenet_model_name;
    ringbuf_handle_t audio_tx_ringbuf;
} sr_service_config_t;

typedef struct {
    sr_service_state_t state;
    bool wake_ready;
    bool active;
    bool wake_latched;
    bool voice_activity_enabled;
    bool audio_publish_enabled;
    bool voice_activity_active;
    esp_err_t last_error;

    int64_t last_wake_ms;

    uint32_t rms;
    int16_t peak;
} sr_service_snapshot_t;

typedef void (*sr_service_event_cb_t)(sr_service_event_t event, void *ctx);

void sr_service_config_init_defaults(sr_service_config_t *config);

esp_err_t sr_service_start(const sr_service_config_t *config,
                           sr_service_event_cb_t cb,
                           void *cb_ctx);
esp_err_t sr_service_stop(void);

esp_err_t sr_service_set_active(bool active);
esp_err_t sr_service_set_voice_activity_enabled(bool enabled);
esp_err_t sr_service_set_audio_publish_enabled(bool enabled);
esp_err_t sr_service_publish_voice_prefix(void);
esp_err_t sr_service_clear_audio_tx(void);
esp_err_t sr_service_reset_wake(void);

sr_service_snapshot_t sr_service_get_snapshot(void);

#if defined(SR_SERVICE_HOST_TEST) || TEST_SR_TTS_ECHO_UPLOAD_ENABLED || TEST_WS1_SMOKE_ENABLED || TEST_APP_KEY_INTERRUPT_SMOKE_ENABLED
#ifdef SR_SERVICE_HOST_TEST
void sr_service_test_reset(void);
#endif
esp_err_t sr_service_test_feed_wake(void);
#endif

#ifdef TEST_SR_WAKE_SMOKE_ENABLED
void sr_service_test_set_mic_gain_db(float gain_db);
#endif

#ifdef __cplusplus
}
#endif
