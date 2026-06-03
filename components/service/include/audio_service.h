#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define AUDIO_SERVICE_DEFAULT_SAMPLE_RATE_HZ      16000U
#define AUDIO_SERVICE_DEFAULT_CHANNEL_COUNT       1U
#define AUDIO_SERVICE_DEFAULT_BITS_PER_SAMPLE     16U
#define AUDIO_SERVICE_DEFAULT_FRAME_SAMPLES       512U
#define AUDIO_SERVICE_DEFAULT_VOLUME              60
#define AUDIO_SERVICE_DEFAULT_MIC_SELECT          0x01U
#define AUDIO_SERVICE_SR_AEC_MIC_SELECT           0x07U
#define AUDIO_SERVICE_DEFAULT_MIC_GAIN_DB         12.0f

typedef enum {
    AUDIO_STATE_IDLE = 0,
    AUDIO_STATE_INPUT,
    AUDIO_STATE_OUTPUT,
    AUDIO_STATE_FULL_DUPLEX,
    AUDIO_STATE_ERROR,
} audio_state_t;

typedef uint32_t audio_input_token_t;
typedef uint32_t audio_output_token_t;

#define AUDIO_SERVICE_TOKEN_NONE 0U

typedef enum {
    AUDIO_EVENT_NONE = 0,
    AUDIO_EVENT_INPUT_STARTED,
    AUDIO_EVENT_INPUT_STOPPED,
    AUDIO_EVENT_INPUT_FAILED,
    AUDIO_EVENT_OUTPUT_STARTED,
    AUDIO_EVENT_OUTPUT_STOPPED,
    AUDIO_EVENT_OUTPUT_FAILED,
} audio_event_t;

typedef struct {
    uint32_t sample_rate_hz;
    uint8_t channel_count;
    uint8_t bits_per_sample;
    uint16_t frame_samples;
    uint8_t mic_select;
    float mic_gain_db;
} audio_input_config_t;

typedef struct {
    uint32_t sample_rate_hz;
    uint8_t channel_count;
    uint8_t bits_per_sample;
    int volume;
} audio_output_config_t;

typedef struct {
    audio_state_t state;
    audio_event_t last_event;
    esp_err_t last_error;

    bool input_active;
    bool output_active;

    size_t input_bytes;
    size_t output_bytes;

    uint32_t input_rms;
    int16_t input_peak;

    int volume;
} audio_snapshot_t;

esp_err_t audio_service_init(void);
esp_err_t audio_service_reset(void);

void audio_service_get_snapshot(audio_snapshot_t *out);

bool audio_service_is_input_active(void);
bool audio_service_is_output_active(void);
bool audio_service_is_full_duplex(void);
bool audio_service_is_busy(void);

esp_err_t audio_service_start_input(const audio_input_config_t *config,
                                    audio_input_token_t *out_token);
int audio_service_read_input(audio_input_token_t token,
                             void *buffer,
                             size_t size,
                             uint32_t timeout_ms);
esp_err_t audio_service_stop_input(audio_input_token_t *token);

esp_err_t audio_service_start_output(const audio_output_config_t *config,
                                     audio_output_token_t *out_token);
int audio_service_write_output(audio_output_token_t token,
                               const void *data,
                               size_t size,
                               uint32_t timeout_ms);
esp_err_t audio_service_stop_output(audio_output_token_t *token);
esp_err_t audio_service_set_volume(audio_output_token_t token, int volume);
esp_err_t audio_service_try_set_volume(audio_output_token_t token, int volume);

#ifdef __cplusplus
}
#endif
