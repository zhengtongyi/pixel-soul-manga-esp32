#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "ai_service.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SR_SERVICE_MODEL_PARTITION_LABEL  "model"
#define SR_SERVICE_WAKENET_MODEL_NAME     "wn9s_nihaoxiaozhi"
#define SR_SERVICE_SAMPLE_RATE_HZ         16000U
/* AFE fetch 输出给云端的是单通道；实测 ES7210 TDM slot 为 M/R/M/N。 */
#define SR_SERVICE_CHANNEL_COUNT          1U
#define SR_SERVICE_INPUT_CHANNEL_COUNT    4U
#define SR_SERVICE_AFE_INPUT_FORMAT       "MRMN"
#define SR_SERVICE_BITS_PER_SAMPLE        16U
#define SR_SERVICE_FRAME_SAMPLES          512U
#define SR_SERVICE_WAKE_DEDUP_US          200000LL
#define SR_SERVICE_SPEECH_START_WINDOW_MS 96U
#define SR_SERVICE_SILENCE_END_WINDOW_MS  128U
#define SR_SERVICE_INTERRUPT_CONFIRM_MS   600U
#define SR_SERVICE_SPEECH_START_MIN_RMS   0U
#define SR_SERVICE_MAX_RECORD_MS          10000U
#define SR_SERVICE_MAX_AUDIO_BYTES        (32000U * 10U)
#define SR_SERVICE_PRE_ROLL_MS            500U
#define SR_SERVICE_PLAYBACK_IGNORE_MS     500U
#define SR_SERVICE_WAKE_SUPPRESS_MS       6000U

typedef enum {
    SR_SERVICE_STATE_DISABLED = 0,
    SR_SERVICE_STATE_INIT,
    SR_SERVICE_STATE_LISTENING,
    SR_SERVICE_STATE_WAKE_DETECTED,
    SR_SERVICE_STATE_SPEECH_ACTIVE,
    SR_SERVICE_STATE_PLAYBACK_GUARD,
    SR_SERVICE_STATE_PAUSED,
    SR_SERVICE_STATE_ERROR,
} sr_service_state_t;

typedef enum {
    SR_SERVICE_EVENT_WAKE_WORD = 0,
    SR_SERVICE_EVENT_SPEECH_START,
    SR_SERVICE_EVENT_SPEECH_END,
    SR_SERVICE_EVENT_INTERRUPT,
    SR_SERVICE_EVENT_TIMEOUT,
    SR_SERVICE_EVENT_ERROR,
} sr_service_event_t;

typedef struct {
    bool enable_wake_word;
    bool enable_vad;
    const char *model_partition_label;
    const char *wakenet_model_name;
    uint32_t speech_start_window_ms;
    uint32_t silence_end_window_ms;
    uint32_t interrupt_confirm_ms;
    uint32_t speech_start_min_rms;
    uint32_t max_record_ms;
    uint32_t max_bytes;
    uint32_t pre_roll_ms;
    uint32_t playback_ignore_ms;
} sr_service_config_t;

typedef struct {
    sr_service_state_t state;
    bool wake_ready;
    bool vad_ready;
    bool speech_active;
    bool playback_guard;
    bool paused;
    esp_err_t last_error;

    int64_t last_wake_ms;
    int64_t last_speech_start_ms;
    int64_t last_speech_end_ms;

    size_t current_bytes;
    uint32_t current_duration_ms;

    uint32_t rms;
    int16_t peak;
} sr_service_snapshot_t;

typedef void (*sr_service_event_cb_t)(sr_service_event_t event, void *ctx);

void sr_service_config_init_defaults(sr_service_config_t *config);

esp_err_t sr_service_start(const sr_service_config_t *config,
                           sr_service_event_cb_t cb,
                           void *cb_ctx);
esp_err_t sr_service_stop(void);

esp_err_t sr_service_pause(void);
esp_err_t sr_service_resume(void);

esp_err_t sr_service_set_ai_state(ai_service_state_t state);
esp_err_t sr_service_set_playback_active(bool active);

esp_err_t sr_service_take_turn_audio(uint8_t **data,
                                     size_t *size,
                                     uint32_t *duration_ms);
void sr_service_release_turn_audio(uint8_t *data);

sr_service_snapshot_t sr_service_get_snapshot(void);

#ifdef SR_SERVICE_HOST_TEST
void sr_service_test_reset(void);
esp_err_t sr_service_test_feed_wake(void);
esp_err_t sr_service_test_feed_vad(bool speech,
                                   const void *pcm,
                                   size_t bytes,
                                   uint32_t frame_ms);
#endif

#ifdef __cplusplus
}
#endif
