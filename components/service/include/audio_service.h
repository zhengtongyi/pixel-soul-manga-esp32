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
#define AUDIO_SERVICE_DEFAULT_VOLUME              70
#define AUDIO_SERVICE_DEFAULT_MIC_SELECT          0x01U
#define AUDIO_SERVICE_DEFAULT_MIC_GAIN_DB         24.0f

typedef enum {
    AUDIO_STATE_IDLE = 0,
    AUDIO_STATE_INPUT,
    AUDIO_STATE_OUTPUT,
    AUDIO_STATE_FULL_DUPLEX,
    AUDIO_STATE_ERROR,
} audio_state_t;

typedef enum {
    AUDIO_INPUT_OWNER_NONE = 0,
    AUDIO_INPUT_OWNER_SR,
    AUDIO_INPUT_OWNER_RECORDING,
    AUDIO_INPUT_OWNER_TEST,
} audio_input_owner_t;

typedef enum {
    AUDIO_OUTPUT_OWNER_NONE = 0,
    AUDIO_OUTPUT_OWNER_AI,
    AUDIO_OUTPUT_OWNER_APP,
    AUDIO_OUTPUT_OWNER_TEST,
} audio_output_owner_t;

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
    audio_input_owner_t owner;
    uint32_t sample_rate_hz;
    uint8_t channel_count;
    uint8_t bits_per_sample;
    uint16_t frame_samples;
    uint8_t mic_select;
    float mic_gain_db;
} audio_input_config_t;

typedef struct {
    audio_output_owner_t owner;
    uint32_t sample_rate_hz;
    uint8_t channel_count;
    uint8_t bits_per_sample;
    int volume;
} audio_output_config_t;

typedef struct {
    audio_state_t state;
    audio_event_t last_event;
    esp_err_t last_error;

    audio_input_owner_t input_owner;
    audio_output_owner_t output_owner;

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

esp_err_t audio_service_start_input(const audio_input_config_t *config);
int audio_service_read_input(void *buffer, size_t size, uint32_t timeout_ms);
esp_err_t audio_service_stop_input(audio_input_owner_t owner);

esp_err_t audio_service_start_output(const audio_output_config_t *config);
int audio_service_write_output(const void *data, size_t size, uint32_t timeout_ms);
esp_err_t audio_service_stop_output(audio_output_owner_t owner);
esp_err_t audio_service_set_volume(int volume);

#ifdef __cplusplus
}
#endif
