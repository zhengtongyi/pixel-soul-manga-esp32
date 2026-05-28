#include "tts_player.h"

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include "audio_service.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define TTS_PLAYER_TASK_STACK_BYTES 4096U
#define TTS_PLAYER_TASK_PRIORITY    5U
#define TTS_PLAYER_WRITE_TIMEOUT_MS 1000U
#define TTS_PLAYER_STOP_WAIT_MS     1000U

static const char *TAG = "tts_player";

struct tts_player {
    tts_player_config_t config;
    TaskHandle_t task;
    audio_output_token_t output_token;
    uint8_t *pcm_buf;
    size_t pcm_bytes;
    volatile bool stop_requested;
    volatile bool running;
};

static void tts_player_task(void *arg)
{
    tts_player_t *player = arg;

    while (!player->stop_requested) {
        int read = rb_read(player->config.audio_rx_ringbuf,
                           (char *)player->pcm_buf,
                           (int)player->pcm_bytes,
                           portMAX_DELAY);
        if (player->stop_requested) {
            break;
        }
        if (read <= 0) {
            continue;
        }

        /* 播放器只搬运 PCM，session/turn 归属由上层会话模块处理。 */
        int written = audio_service_write_output(player->output_token,
                                                 player->pcm_buf,
                                                 (size_t)read,
                                                 TTS_PLAYER_WRITE_TIMEOUT_MS);
        if (written != read) {
            ESP_LOGW(TAG, "audio write short written=%d read=%d", written, read);
        }
    }

    player->running = false;
    player->task = NULL;
    vTaskDelete(NULL);
}

void tts_player_config_init_defaults(tts_player_config_t *config)
{
    if (config == NULL) {
        return;
    }

    *config = (tts_player_config_t){
        .audio_rx_ringbuf = NULL,
        .sample_rate_hz = AUDIO_SERVICE_DEFAULT_SAMPLE_RATE_HZ,
        .channel_count = AUDIO_SERVICE_DEFAULT_CHANNEL_COUNT,
        .bits_per_sample = AUDIO_SERVICE_DEFAULT_BITS_PER_SAMPLE,
        .frame_samples = AUDIO_SERVICE_DEFAULT_FRAME_SAMPLES,
        .volume = AUDIO_SERVICE_DEFAULT_VOLUME,
    };
}

esp_err_t tts_player_create(tts_player_t **out_player, const tts_player_config_t *config)
{
    if (out_player == NULL || config == NULL || config->audio_rx_ringbuf == NULL ||
        config->sample_rate_hz == 0 || config->channel_count == 0 ||
        config->bits_per_sample == 0 || config->frame_samples == 0) {
        return ESP_ERR_INVALID_ARG;
    }

    tts_player_t *player = calloc(1, sizeof(*player));
    if (player == NULL) {
        return ESP_ERR_NO_MEM;
    }

    player->config = *config;
    player->output_token = AUDIO_SERVICE_TOKEN_NONE;
    player->pcm_bytes = (size_t)config->frame_samples *
                        (size_t)config->channel_count *
                        (size_t)config->bits_per_sample / 8U;
    player->pcm_buf = malloc(player->pcm_bytes);
    if (player->pcm_buf == NULL) {
        free(player);
        return ESP_ERR_NO_MEM;
    }

    *out_player = player;
    return ESP_OK;
}

esp_err_t tts_player_start(tts_player_t *player)
{
    if (player == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (player->running) {
        return ESP_OK;
    }

    audio_output_config_t output_config = {
        .sample_rate_hz = player->config.sample_rate_hz,
        .channel_count = player->config.channel_count,
        .bits_per_sample = player->config.bits_per_sample,
        .volume = player->config.volume,
    };
    esp_err_t ret = audio_service_start_output(&output_config, &player->output_token);
    if (ret != ESP_OK) {
        return ret;
    }

    player->stop_requested = false;
    player->running = true;
    if (xTaskCreate(tts_player_task,
                    "tts_player",
                    TTS_PLAYER_TASK_STACK_BYTES,
                    player,
                    TTS_PLAYER_TASK_PRIORITY,
                    &player->task) != pdPASS) {
        player->running = false;
        (void)audio_service_stop_output(&player->output_token);
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

esp_err_t tts_player_clear(tts_player_t *player)
{
    if (player == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    /* clear 只丢弃尚未播放的 PCM，不改变 output token 和 task 生命周期。 */
    return rb_reset(player->config.audio_rx_ringbuf);
}

esp_err_t tts_player_stop(tts_player_t *player)
{
    if (player == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!player->running) {
        return ESP_OK;
    }

    player->stop_requested = true;
    (void)rb_unblock_reader(player->config.audio_rx_ringbuf);

    const int loops = TTS_PLAYER_STOP_WAIT_MS / 10;
    for (int i = 0; i < loops && player->running; ++i) {
        vTaskDelay(pdMS_TO_TICKS(10));
    }

    if (player->running) {
        return ESP_ERR_TIMEOUT;
    }
    return audio_service_stop_output(&player->output_token);
}

void tts_player_destroy(tts_player_t *player)
{
    if (player == NULL) {
        return;
    }

    (void)tts_player_stop(player);
    free(player->pcm_buf);
    free(player);
}
