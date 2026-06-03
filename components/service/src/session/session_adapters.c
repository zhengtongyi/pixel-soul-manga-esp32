#include "session_internal.h"

#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "audio_service.h"
#include "sr_service.h"
#include "tts_player.h"
#include "websocket_task.h"

#ifndef TEST_SESSION_SCENARIO_ENABLED
#define TEST_SESSION_SCENARIO_ENABLED 0
#endif

#ifndef TEST_SESSION_CLOUD_SMOKE_ENABLED
#define TEST_SESSION_CLOUD_SMOKE_ENABLED 0
#endif

#define SESSION_TEST_BYPASS_AUDIO (TEST_SESSION_SCENARIO_ENABLED || TEST_SESSION_CLOUD_SMOKE_ENABLED)

#define SESSION_DEFAULT_JSON_QUEUE_LEN 8U
#define SESSION_ADAPTER_SEND_TIMEOUT_MS 1000U
#define SESSION_ADAPTER_CLOSE_WAIT_MS   1000U
#define SESSION_ADAPTER_CLOSE_POLL_MS   20U
#define SESSION_OUTPUT_MUTE_VOLUME      0
#define SESSION_PCM_BYTES_PER_MS        32U

static websocket_task_t *s_session_ws_task;
static QueueHandle_t s_session_ws_tx_queue;
static QueueHandle_t s_session_ws_rx_queue;
static tts_player_t *s_session_tts_player;
static tts_player_config_t s_session_tts_config;
static bool s_session_tts_config_ready;
static int s_session_tts_base_volume = AUDIO_SERVICE_DEFAULT_VOLUME;
static bool s_session_output_ducking;
#if SESSION_TEST_BYPASS_AUDIO
static ringbuf_handle_t s_session_audio_rx_ringbuf;
#endif

static void session_adapter_bind_websocket_task(websocket_task_t *task)
{
    s_session_ws_task = task;
}

static void session_adapter_delete_queues(void)
{
    if (s_session_ws_tx_queue != NULL) {
        vQueueDeleteWithCaps(s_session_ws_tx_queue);
        s_session_ws_tx_queue = NULL;
    }
    if (s_session_ws_rx_queue != NULL) {
        vQueueDeleteWithCaps(s_session_ws_rx_queue);
        s_session_ws_rx_queue = NULL;
    }
}

static void session_adapter_destroy_tts_player(void)
{
    if (s_session_tts_player != NULL) {
        tts_player_destroy(s_session_tts_player);
        s_session_tts_player = NULL;
    }
    s_session_output_ducking = false;
    s_session_tts_base_volume = AUDIO_SERVICE_DEFAULT_VOLUME;
    s_session_tts_config_ready = false;
    s_session_tts_config = (tts_player_config_t){0};
}

static void session_adapter_cleanup_failed_start(websocket_task_t *task, bool destroy_tts)
{
    if (task != NULL) {
        websocket_task_destroy(task);
    }
    session_adapter_delete_queues();
    if (destroy_tts) {
        (void)tts_player_stop(s_session_tts_player);
        session_adapter_destroy_tts_player();
    }
}

esp_err_t session_adapter_start_transport(const session_config_t *config)
{
    if (config == NULL || config->websocket_uri == NULL ||
        config->audio_tx_ringbuf == NULL || config->audio_rx_ringbuf == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    bool tts_created = false;
#if SESSION_TEST_BYPASS_AUDIO
    s_session_audio_rx_ringbuf = config->audio_rx_ringbuf;
#else
    if (s_session_tts_player == NULL) {
        tts_player_config_t tts_config;
        tts_player_config_init_defaults(&tts_config);
        tts_config.audio_rx_ringbuf = config->audio_rx_ringbuf;
        s_session_tts_config = tts_config;
        s_session_tts_config_ready = true;
        s_session_tts_base_volume = tts_config.volume;
        s_session_output_ducking = false;
        esp_err_t tts_ret = tts_player_create(&s_session_tts_player, &tts_config);
        if (tts_ret != ESP_OK) {
            return tts_ret;
        }
        tts_ret = tts_player_start(s_session_tts_player);
        if (tts_ret != ESP_OK) {
            tts_player_destroy(s_session_tts_player);
            s_session_tts_player = NULL;
            return tts_ret;
        }
        tts_created = true;
    }
#endif

    if (s_session_ws_task != NULL) {
        return ESP_OK;
    }

    uint32_t queue_len = config->json_queue_len ? config->json_queue_len : SESSION_DEFAULT_JSON_QUEUE_LEN;
    s_session_ws_tx_queue = xQueueCreateWithCaps(queue_len,
                                                sizeof(websocket_tx_item_t),
                                                MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_session_ws_rx_queue = xQueueCreateWithCaps(queue_len,
                                                sizeof(websocket_rx_item_t),
                                                MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (s_session_ws_tx_queue == NULL || s_session_ws_rx_queue == NULL) {
        session_adapter_cleanup_failed_start(NULL, tts_created);
        return ESP_ERR_NO_MEM;
    }

    websocket_task_config_t ws_config = {
        .uri = config->websocket_uri,
        .tx_queue = s_session_ws_tx_queue,
        .rx_queue = s_session_ws_rx_queue,
        .audio_tx_ringbuf = config->audio_tx_ringbuf,
        .audio_rx_ringbuf = config->audio_rx_ringbuf,
        .rx_idle_timeout_ms = config->server_message_timeout_ms,
    };

    websocket_task_t *task = NULL;
    esp_err_t ret = websocket_task_create(&task, &ws_config);
    if (ret != ESP_OK) {
        session_adapter_cleanup_failed_start(task, tts_created);
        return ret;
    }

    ret = websocket_task_start(task);
    if (ret != ESP_OK) {
        session_adapter_cleanup_failed_start(task, tts_created);
        return ret;
    }

    session_adapter_bind_websocket_task(task);
    websocket_task_notify_connect(task);
    return ESP_OK;
}

esp_err_t session_adapter_poll_websocket_rx(session_ws_rx_item_t *out, uint32_t timeout_ms)
{
    if (out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_session_ws_rx_queue == NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    websocket_rx_item_t item = {0};
    if (xQueueReceive(s_session_ws_rx_queue, &item, pdMS_TO_TICKS(timeout_ms)) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }

    *out = (session_ws_rx_item_t){
        .error = item.error,
        .len = item.len,
    };

    switch (item.type) {
    case WEBSOCKET_RX_JSON:
        out->type = SESSION_WS_RX_JSON;
        if (item.len >= sizeof(out->data)) {
            return ESP_ERR_INVALID_SIZE;
        }
        memcpy(out->data, item.data, item.len);
        out->data[item.len] = '\0';
        break;
    case WEBSOCKET_RX_CLOSED:
        out->type = SESSION_WS_RX_CLOSED;
        break;
    case WEBSOCKET_RX_ERROR:
        out->type = SESSION_WS_RX_ERROR;
        break;
    case WEBSOCKET_RX_IDLE_TIMEOUT:
        out->type = SESSION_WS_RX_IDLE_TIMEOUT;
        break;
    default:
        return ESP_ERR_INVALID_STATE;
    }
    return ESP_OK;
}

esp_err_t session_adapter_send_json(const char *json, size_t len)
{
    if (s_session_ws_task == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    return websocket_task_send_json(s_session_ws_task, json, len, pdMS_TO_TICKS(SESSION_ADAPTER_SEND_TIMEOUT_MS));
}

esp_err_t session_adapter_close_transport(void)
{
    esp_err_t ret = ESP_OK;
    if (s_session_ws_task != NULL) {
        ret = websocket_task_close(s_session_ws_task, pdMS_TO_TICKS(SESSION_ADAPTER_SEND_TIMEOUT_MS));
        for (uint32_t waited_ms = 0;
             waited_ms < SESSION_ADAPTER_CLOSE_WAIT_MS &&
             websocket_task_get_state(s_session_ws_task) != WS_STATE_DISCONNECTED;
             waited_ms += SESSION_ADAPTER_CLOSE_POLL_MS) {
            vTaskDelay(pdMS_TO_TICKS(SESSION_ADAPTER_CLOSE_POLL_MS));
        }
        websocket_task_destroy(s_session_ws_task);
        s_session_ws_task = NULL;
    }
    session_adapter_delete_queues();
#if SESSION_TEST_BYPASS_AUDIO
    s_session_audio_rx_ringbuf = NULL;
#endif
    return ret;
}

esp_err_t session_adapter_set_downlink_enabled(bool enabled)
{
#if SESSION_TEST_BYPASS_AUDIO
    (void)enabled;
    return ESP_OK;
#else
    if (enabled && s_session_tts_player != NULL) {
        (void)tts_player_resume(s_session_tts_player);
        s_session_output_ducking = false;
    }
    if (s_session_ws_task == NULL) {
        return ESP_OK;
    }
    return websocket_task_set_rx_audio_enabled(s_session_ws_task, enabled);
#endif
}

esp_err_t session_adapter_set_voice_activity_enabled(bool enabled)
{
#if SESSION_TEST_BYPASS_AUDIO
    (void)enabled;
    return ESP_OK;
#else
    return sr_service_set_voice_activity_enabled(enabled);
#endif
}

esp_err_t session_adapter_set_audio_publish_enabled(bool enabled)
{
#if SESSION_TEST_BYPASS_AUDIO
    (void)enabled;
    return ESP_OK;
#else
    return sr_service_set_audio_publish_enabled(enabled);
#endif
}

esp_err_t session_adapter_publish_voice_prefix(void)
{
#if SESSION_TEST_BYPASS_AUDIO
    return ESP_OK;
#else
    return sr_service_publish_voice_prefix();
#endif
}

esp_err_t session_adapter_clear_uplink(void)
{
#if SESSION_TEST_BYPASS_AUDIO
    return ESP_OK;
#else
    return sr_service_clear_audio_tx();
#endif
}

esp_err_t session_adapter_clear_downlink(void)
{
#if SESSION_TEST_BYPASS_AUDIO
    if (s_session_audio_rx_ringbuf == NULL) {
        return ESP_OK;
    }
    return rb_reset(s_session_audio_rx_ringbuf);
#else
    if (s_session_tts_player == NULL) {
        return ESP_OK;
    }
    return tts_player_clear(s_session_tts_player);
#endif
}

esp_err_t session_adapter_interrupt_downlink(void)
{
#if SESSION_TEST_BYPASS_AUDIO
    if (s_session_audio_rx_ringbuf == NULL) {
        return ESP_OK;
    }
    return rb_reset(s_session_audio_rx_ringbuf);
#else
    if (s_session_tts_player == NULL) {
        return ESP_OK;
    }
    esp_err_t ret = tts_player_interrupt(s_session_tts_player);
    s_session_output_ducking = false;
    if (s_session_tts_config_ready) {
        s_session_tts_base_volume = s_session_tts_config.volume;
    }
    return ret;
#endif
}

esp_err_t session_adapter_stop_downlink(void)
{
#if SESSION_TEST_BYPASS_AUDIO
    if (s_session_audio_rx_ringbuf != NULL) {
        (void)rb_unblock_reader(s_session_audio_rx_ringbuf);
    }
    return ESP_OK;
#else
    esp_err_t ret = ESP_OK;
    if (s_session_tts_player != NULL) {
        ret = tts_player_stop(s_session_tts_player);
        session_adapter_destroy_tts_player();
    }
    return ret;
#endif
}

esp_err_t session_adapter_set_output_ducking(bool enabled)
{
#if SESSION_TEST_BYPASS_AUDIO
    (void)enabled;
    return ESP_OK;
#else
    if (s_session_tts_player == NULL) {
        return enabled ? ESP_ERR_INVALID_STATE : ESP_OK;
    }
    if (s_session_output_ducking == enabled) {
        return ESP_OK;
    }
    int target_volume = enabled ? SESSION_OUTPUT_MUTE_VOLUME : s_session_tts_base_volume;
    esp_err_t ret = tts_player_set_volume(s_session_tts_player, target_volume);
    if (ret == ESP_OK) {
        s_session_output_ducking = enabled;
    }
    return ret;
#endif
}

esp_err_t session_adapter_get_output_snapshot(session_output_snapshot_t *out)
{
    if (out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    *out = (session_output_snapshot_t){0};
#if SESSION_TEST_BYPASS_AUDIO
    if (s_session_audio_rx_ringbuf != NULL) {
        int queued_bytes = rb_bytes_filled(s_session_audio_rx_ringbuf);
        if (queued_bytes > 0) {
            out->playback_active = true;
            out->backlog_ms = (uint32_t)queued_bytes / SESSION_PCM_BYTES_PER_MS;
        }
    }
#else
    if (s_session_tts_player != NULL) {
        tts_player_snapshot_t player_snapshot;
        tts_player_get_snapshot(s_session_tts_player, &player_snapshot);
        out->playback_active = player_snapshot.playback_active;
        out->backlog_ms = player_snapshot.backlog_ms;
    }
#endif
    return ESP_OK;
}
