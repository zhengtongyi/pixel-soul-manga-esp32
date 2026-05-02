#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_codec_dev.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    AUDIO_CODEC_OK = 0,
    AUDIO_CODEC_ERR_INVALID_ARG = -1,
    AUDIO_CODEC_ERR_INVALID_STATE = -2,
    AUDIO_CODEC_ERR_NO_MEM = -3,
    AUDIO_CODEC_ERR_TIMEOUT = -4,
    AUDIO_CODEC_ERR_IO = -5,
    AUDIO_CODEC_ERR_NOT_SUPPORTED = -6,
} audio_codec_err_t;

typedef struct {
    int sample_rate;
    int channels;
    int bits_per_sample;
    int frame_samples;
    uint8_t mic_select;
    float mic_gain_db;
} audio_codec_input_config_t;

typedef struct {
    int sample_rate;
    int channels;
    int bits_per_sample;
    int default_volume;
} audio_codec_output_config_t;

typedef struct {
    bool opened;
    audio_codec_input_config_t config;
    esp_codec_dev_handle_t dev;
    bool dev_ready;
} audio_codec_input_t;

typedef struct {
    bool opened;
    bool stop_requested;
    audio_codec_output_config_t config;
    int volume;
    size_t total_bytes;
    esp_codec_dev_handle_t dev;
    bool dev_ready;
} audio_codec_output_t;

const char *audio_codec_err_to_str(audio_codec_err_t err);
esp_err_t audio_codec_err_to_esp(audio_codec_err_t err);

audio_codec_err_t audio_codec_hw_init_once(void);
audio_codec_err_t audio_codec_hw_deinit_once(void);
bool audio_codec_hw_is_ready(void);

audio_codec_err_t audio_codec_input_open(audio_codec_input_t *input,
                                           const audio_codec_input_config_t *config);
audio_codec_err_t audio_codec_input_close(audio_codec_input_t *input);
int audio_codec_input_read(audio_codec_input_t *input,
                               void *buffer,
                               size_t size,
                               uint32_t timeout_ms);

audio_codec_err_t audio_codec_output_open(audio_codec_output_t *output,
                                            const audio_codec_output_config_t *config);
audio_codec_err_t audio_codec_output_close(audio_codec_output_t *output);
int audio_codec_output_write(audio_codec_output_t *output,
                                 const void *data,
                                 size_t size,
                                 uint32_t timeout_ms);
audio_codec_err_t audio_codec_output_set_volume(audio_codec_output_t *output,
                                                  int volume);

#ifdef __cplusplus
}
#endif
