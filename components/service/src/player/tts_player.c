#include "tts_player.h"

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include "audio_service.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define TTS_PLAYER_TASK_STACK_BYTES 4096U
#define TTS_PLAYER_TASK_PRIORITY    5U
#define TTS_PLAYER_WRITE_TIMEOUT_MS 1000U
#define TTS_PLAYER_STOP_WAIT_MS     1000U
#define TTS_PLAYER_PCM_BYTES_PER_MS 32U
#define TTS_PLAYER_DRAIN_GRACE_MS     120U

static const char *TAG = "tts_player";

struct tts_player {
    tts_player_config_t config;
    TaskHandle_t task;
    audio_output_token_t output_token;
    uint8_t *pcm_buf;
    size_t pcm_bytes;
    volatile bool stop_requested;
    volatile bool running;
    volatile uint32_t interrupt_generation;
    volatile int64_t last_pcm_write_ms;
};

static int64_t tts_player_now_ms(void)
{
    return esp_timer_get_time() / 1000;
}

static void tts_player_task(void *arg)
{
    tts_player_t *player = arg;

    while (!player->stop_requested) {
        uint32_t read_generation = player->interrupt_generation;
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
        if (read_generation != player->interrupt_generation) {
            continue;
        }
        /* 播放器只搬运 PCM，session/turn 归属由上层会话模块处理。 */
        int written = audio_service_write_output(player->output_token,
                                                 player->pcm_buf,
                                                 (size_t)read,
                                                 TTS_PLAYER_WRITE_TIMEOUT_MS);
        if (read_generation != player->interrupt_generation) {
            player->last_pcm_write_ms = 0;
            continue;
        }
        if (written > 0) {
            player->last_pcm_write_ms = tts_player_now_ms();
        }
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
    player->last_pcm_write_ms = 0;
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

esp_err_t tts_player_set_volume(tts_player_t *player, int volume)
{
    if (player == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!player->running || player->output_token == AUDIO_SERVICE_TOKEN_NONE) {
        ESP_LOGW(TAG, "TTS_VOLUME volume=%d ret=%s", volume, esp_err_to_name(ESP_ERR_INVALID_STATE));
        return ESP_ERR_INVALID_STATE;
    }

    esp_err_t ret = audio_service_set_volume(player->output_token, volume);
    if (ret == ESP_OK) {
        ESP_LOGI(TAG, "TTS_VOLUME volume=%d ret=%s", volume, esp_err_to_name(ret));
    } else {
        ESP_LOGW(TAG, "TTS_VOLUME volume=%d ret=%s", volume, esp_err_to_name(ret));
    }
    return ret;
}

esp_err_t tts_player_resume(tts_player_t *player)
{
    if (player == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    return tts_player_set_volume(player, player->config.volume);
}

void tts_player_get_snapshot(tts_player_t *player, tts_player_snapshot_t *out)
{
    if (out == NULL) {
        return;
    }

    tts_player_snapshot_t snapshot = {0};
    if (player == NULL) {
        *out = snapshot;
        return;
    }

    int queued_bytes = rb_bytes_filled(player->config.audio_rx_ringbuf);
    if (queued_bytes < 0) {
        queued_bytes = 0;
    }

    snapshot.running = player->running;
    snapshot.queued_bytes = (uint32_t)queued_bytes;
    snapshot.backlog_ms = snapshot.queued_bytes / TTS_PLAYER_PCM_BYTES_PER_MS;

    const int64_t now_ms = tts_player_now_ms();
    const bool recently_wrote_pcm =
        player->last_pcm_write_ms > 0 &&
        now_ms - player->last_pcm_write_ms <= TTS_PLAYER_DRAIN_GRACE_MS;
    snapshot.playback_active =
        snapshot.running && (snapshot.queued_bytes > 0 || recently_wrote_pcm);

    *out = snapshot;
}

esp_err_t tts_player_clear(tts_player_t *player)
{
    if (player == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    /* clear 只丢弃尚未播放的 PCM，不改变 output token 和 task 生命周期。 */
    player->last_pcm_write_ms = 0;
    return rb_reset(player->config.audio_rx_ringbuf);
}

esp_err_t tts_player_interrupt(tts_player_t *player)
{
    if (player == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    ++player->interrupt_generation;
    player->last_pcm_write_ms = 0;
    esp_err_t ret = rb_reset(player->config.audio_rx_ringbuf);
    (void)rb_unblock_reader(player->config.audio_rx_ringbuf);
    return ret;
}

esp_err_t tts_player_stop(tts_player_t *player)
{
    if (player == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!player->running) {
        return ESP_OK;
    }

    (void)audio_service_set_volume(player->output_token, player->config.volume);
    player->stop_requested = true;
    (void)rb_unblock_reader(player->config.audio_rx_ringbuf);

    const int loops = TTS_PLAYER_STOP_WAIT_MS / 10;
    for (int i = 0; i < loops && player->running; ++i) {
        vTaskDelay(pdMS_TO_TICKS(10));
    }

    if (player->running) {
        return ESP_ERR_TIMEOUT;
    }
    player->last_pcm_write_ms = 0;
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
