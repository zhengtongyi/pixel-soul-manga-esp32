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
#define AUDIO_SERVICE_DEFAULT_VOLUME              30
#define AUDIO_SERVICE_DEFAULT_MIC_SELECT          0x01U
#define AUDIO_SERVICE_DEFAULT_MIC_GAIN_DB         24.0f

typedef enum {
    AUDIO_STATE_IDLE = 0,
    AUDIO_STATE_RECORDING,
    AUDIO_STATE_PLAYING,
    AUDIO_STATE_FULL_DUPLEX,
    AUDIO_STATE_ERROR,
} audio_state_t;

typedef enum {
    AUDIO_LINK_STATE_CLOSED = 0,
    AUDIO_LINK_STATE_OPENED,
    AUDIO_LINK_STATE_ERROR,
} audio_link_state_t;

typedef struct {
    audio_link_state_t input;
    audio_link_state_t output;
} audio_service_state_t;

typedef struct {
    uint64_t bytes;
    uint64_t frames;
    uint32_t rms;
    int16_t peak;
} audio_input_stats_t;

typedef struct {
    uint64_t bytes;
    uint64_t frames;
} audio_output_stats_t;

typedef enum {
    AUDIO_RECORD_TARGET_MEMORY = 0,
    AUDIO_RECORD_TARGET_SD_FILE,
} audio_record_target_t;

typedef enum {
    AUDIO_EVENT_NONE = 0,
    AUDIO_EVENT_RECORD_STARTED,
    AUDIO_EVENT_RECORD_STOPPED,
    AUDIO_EVENT_RECORD_FAILED,
    AUDIO_EVENT_PLAYBACK_STARTED,
    AUDIO_EVENT_PLAYBACK_STOPPED,
    AUDIO_EVENT_PLAYBACK_FAILED,
} audio_event_t;

typedef struct {
    audio_record_target_t target;
    uint8_t *buffer;
    size_t buffer_size;
    const char *file_path;
    uint32_t sample_rate_hz;
    uint8_t channel_count;
    uint8_t bits_per_sample;
    uint16_t frame_samples;
    uint8_t mic_select;
    float mic_gain_db;
} audio_record_config_t;

typedef struct {
    uint32_t sample_rate_hz;
    uint8_t channel_count;
    uint8_t bits_per_sample;
    int volume;
} audio_playback_config_t;

typedef struct {
    audio_state_t state;
    audio_event_t last_event;
    audio_record_target_t record_target;
    esp_err_t last_error;
    size_t recorded_bytes;
    size_t played_bytes;
    uint32_t sample_rate_hz;
    uint8_t channel_count;
    uint8_t bits_per_sample;
    uint16_t frame_samples;
    int volume;
    int64_t updated_at_ms;
} audio_snapshot_t;

typedef void (*audio_service_event_cb_t)(audio_event_t event, void *ctx);

esp_err_t audio_service_init(void);
void audio_service_set_event_callback(audio_service_event_cb_t event_cb, void *ctx);
esp_err_t audio_service_reset(void);

esp_err_t audio_input_open(void);
int audio_input_read(void *buffer, size_t size, uint32_t timeout_ms);
esp_err_t audio_input_close(void);

esp_err_t audio_output_open(void);
int audio_output_write(const void *data, size_t size, uint32_t timeout_ms);
esp_err_t audio_output_close(void);

esp_err_t audio_service_start_recording(const audio_record_config_t *config);
int audio_service_read_recording(void *buffer, size_t size, uint32_t timeout_ms);
esp_err_t audio_service_stop_recording(void);
esp_err_t audio_service_fail_recording(esp_err_t reason);

esp_err_t audio_service_start_playback(const audio_playback_config_t *config);
int audio_service_write_playback(const void *data, size_t size, uint32_t timeout_ms);
esp_err_t audio_service_start_playback_file(const char *file_path);
esp_err_t audio_service_stop_playback(void);
esp_err_t audio_service_set_volume(int volume);

audio_service_state_t audio_get_state(void);
audio_link_state_t audio_input_get_state(void);
audio_link_state_t audio_output_get_state(void);
const char *audio_link_state_to_str(audio_link_state_t state);
audio_input_stats_t audio_get_input_stats(void);
audio_output_stats_t audio_get_output_stats(void);

void audio_service_get_snapshot(audio_snapshot_t *out);
bool audio_service_is_recording(void);
bool audio_service_is_busy(void);

#ifdef __cplusplus
}
#endif
