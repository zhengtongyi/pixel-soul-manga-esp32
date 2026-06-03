#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "ringbuf.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct tts_player tts_player_t;

typedef struct {
    ringbuf_handle_t audio_rx_ringbuf;
    uint32_t sample_rate_hz;
    uint8_t channel_count;
    uint8_t bits_per_sample;
    uint16_t frame_samples;
    int volume;
} tts_player_config_t;

typedef struct {
    bool running;
    bool playback_active;
    uint32_t queued_bytes;
    uint32_t backlog_ms;
} tts_player_snapshot_t;

void tts_player_config_init_defaults(tts_player_config_t *config);

esp_err_t tts_player_create(tts_player_t **out_player, const tts_player_config_t *config);
esp_err_t tts_player_start(tts_player_t *player);
esp_err_t tts_player_set_volume(tts_player_t *player, int volume);
esp_err_t tts_player_resume(tts_player_t *player);
void tts_player_get_snapshot(tts_player_t *player, tts_player_snapshot_t *out);
esp_err_t tts_player_clear(tts_player_t *player);
esp_err_t tts_player_interrupt(tts_player_t *player);
esp_err_t tts_player_stop(tts_player_t *player);
void tts_player_destroy(tts_player_t *player);

#ifdef __cplusplus
}
#endif
