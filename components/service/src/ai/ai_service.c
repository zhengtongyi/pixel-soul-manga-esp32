#include "ai_service.h"

#include "ai_service_worker.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_timer.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef AI_SERVICE_CLOUD_URI
/* Default local development cloud relay. Override with -DAI_SERVICE_CLOUD_URI=... when needed. */
#define AI_SERVICE_CLOUD_URI "ws://192.168.1.2:8765"
#endif

#ifndef AI_SERVICE_DEVICE_ID
#define AI_SERVICE_DEVICE_ID ""
#endif

static const char *TAG = "ai_service";

ai_service_ctx_t s_ai;

static esp_err_t post_command(ai_command_t *cmd);

int64_t ai_service_now_ms(void)
{
    return esp_timer_get_time() / 1000;
}

void ai_service_lock(void)
{
    if (s_ai.lock != NULL) {
        xSemaphoreTake(s_ai.lock, portMAX_DELAY);
    }
}

void ai_service_unlock(void)
{
    if (s_ai.lock != NULL) {
        xSemaphoreGive(s_ai.lock);
    }
}

void ai_service_copy_text(char *dst, size_t dst_size, const char *src)
{
    if (dst == NULL || dst_size == 0) {
        return;
    }

    if (src == NULL) {
        dst[0] = '\0';
        return;
    }

    size_t len = strlen(src);
    if (len >= dst_size) {
        len = dst_size - 1;
    }
    memcpy(dst, src, len);
    dst[len] = '\0';
}

void ai_service_notify_event(ai_service_event_t event)
{
    ai_service_event_cb_t cb = s_ai.event_cb;

    if (cb != NULL) {
        cb(event, s_ai.event_ctx);
    }
}

void ai_service_set_state(ai_service_state_t state,
                          bool session_open,
                          esp_err_t error,
                          const char *message,
                          ai_service_event_t event)
{
    ai_service_lock();
    s_ai.snapshot.state = state;
    s_ai.snapshot.session_open = session_open;
    s_ai.snapshot.last_error = error;
    s_ai.snapshot.updated_at_ms = ai_service_now_ms();
    if (message != NULL) {
        ai_service_copy_text(s_ai.snapshot.last_message,
                             sizeof(s_ai.snapshot.last_message),
                             message);
    }
    ai_service_unlock();

    ai_service_notify_event(event);
}

void ai_service_set_error(const char *message, esp_err_t error)
{
    ESP_LOGW(TAG, "AI error: %s (%s)",
             message != NULL ? message : "AI Error",
             esp_err_to_name(error));
    ai_service_set_state(AI_SERVICE_STATE_ERROR,
                         false,
                         error == ESP_OK ? ESP_FAIL : error,
                         message != NULL ? message : "AI Error",
                         AI_SERVICE_EVENT_ERROR);
}

void ai_service_set_connecting_state(void)
{
    ai_service_set_state(AI_SERVICE_STATE_THINKING,
                         true,
                         ESP_OK,
                         "Connecting...",
                         AI_SERVICE_EVENT_THINKING);
}

void ai_service_set_listening_state(void)
{
    ai_service_set_state(AI_SERVICE_STATE_LISTENING,
                         true,
                         ESP_OK,
                         "Listening...",
                         AI_SERVICE_EVENT_LISTENING);
}

void ai_service_free_command(ai_command_t *cmd)
{
    if (cmd != NULL && cmd->pcm != NULL) {
        free(cmd->pcm);
        cmd->pcm = NULL;
        cmd->pcm_len = 0;
    }
}

static void make_device_id(char *out, size_t out_size, const char *configured)
{
    uint8_t mac[6] = {0};

    if (configured != NULL && configured[0] != '\0') {
        ai_service_copy_text(out, out_size, configured);
        return;
    }

    if (esp_read_mac(mac, ESP_MAC_WIFI_STA) == ESP_OK) {
        (void)snprintf(out,
                       out_size,
                       "device_%02x%02x%02x%02x%02x%02x",
                       mac[0],
                       mac[1],
                       mac[2],
                       mac[3],
                       mac[4],
                       mac[5]);
        return;
    }

    ai_service_copy_text(out, out_size, "device_local");
}

void ai_service_make_session_id(void)
{
    ++s_ai.session_counter;
    (void)snprintf(s_ai.snapshot.session_id,
                   sizeof(s_ai.snapshot.session_id),
                   "sess_%08" PRIx32 "_%" PRId64,
                   s_ai.session_counter,
                   ai_service_now_ms());
}

void ai_service_make_turn_id(void)
{
    ++s_ai.turn_counter;
    (void)snprintf(s_ai.snapshot.turn_id,
                   sizeof(s_ai.snapshot.turn_id),
                   "turn_%08" PRIx32 "_%" PRId64,
                   s_ai.turn_counter,
                   ai_service_now_ms());
}

void ai_service_copy_session_id(char *out, size_t out_size)
{
    ai_service_lock();
    ai_service_copy_text(out, out_size, s_ai.snapshot.session_id);
    ai_service_unlock();
}

void ai_service_copy_turn_id(char *out, size_t out_size)
{
    ai_service_lock();
    ai_service_copy_text(out, out_size, s_ai.snapshot.turn_id);
    ai_service_unlock();
}

bool ai_service_session_matches_optional(const char *session_id)
{
    bool matched;

    ai_service_lock();
    matched = session_id == NULL ||
              session_id[0] == '\0' ||
              strcmp(session_id, s_ai.snapshot.session_id) == 0;
    ai_service_unlock();
    return matched;
}

bool ai_service_session_matches_required(const char *session_id)
{
    bool matched;

    ai_service_lock();
    matched = session_id != NULL &&
              session_id[0] != '\0' &&
              strcmp(session_id, s_ai.snapshot.session_id) == 0;
    ai_service_unlock();
    return matched;
}

bool ai_service_turn_matches_required(const char *turn_id)
{
    bool matched;

    ai_service_lock();
    matched = turn_id != NULL &&
              turn_id[0] != '\0' &&
              s_ai.snapshot.turn_id[0] != '\0' &&
              strcmp(turn_id, s_ai.snapshot.turn_id) == 0;
    ai_service_unlock();
    return matched;
}

bool ai_service_is_current_active(uint32_t generation)
{
    bool current;

    ai_service_lock();
    current = s_ai.snapshot.session_open && s_ai.generation == generation;
    ai_service_unlock();
    return current;
}

bool ai_service_worker_enabled(void)
{
    bool enabled;

    ai_service_lock();
    enabled = s_ai.run_enabled;
    ai_service_unlock();
    return enabled;
}

bool ai_service_can_submit_turn(ai_service_state_t *state, bool *session_open)
{
    bool can_submit;

    ai_service_lock();
    if (state != NULL) {
        *state = s_ai.snapshot.state;
    }
    if (session_open != NULL) {
        *session_open = s_ai.snapshot.session_open;
    }
    can_submit = s_ai.snapshot.session_open &&
                 s_ai.snapshot.state == AI_SERVICE_STATE_LISTENING;
    ai_service_unlock();
    return can_submit;
}

bool ai_service_can_report_flow_error(void)
{
    bool can_report;

    ai_service_lock();
    can_report = s_ai.snapshot.session_open &&
                 s_ai.snapshot.state != AI_SERVICE_STATE_ERROR;
    ai_service_unlock();
    return can_report;
}

uint32_t ai_service_current_generation(void)
{
    uint32_t generation;

    ai_service_lock();
    generation = s_ai.generation;
    ai_service_unlock();
    return generation;
}

void ai_service_begin_session(uint32_t *generation)
{
    ai_service_drain_pending_sr_events();

    ai_service_lock();
    ++s_ai.generation;
    if (generation != NULL) {
        *generation = s_ai.generation;
    }
    s_ai.snapshot.session_open = true;
    s_ai.snapshot.state = AI_SERVICE_STATE_THINKING;
    s_ai.snapshot.last_error = ESP_OK;
    s_ai.snapshot.reply_pcm_len = 0;
    s_ai.snapshot.turn_id[0] = '\0';
    ai_service_make_session_id();
    ai_service_copy_text(s_ai.snapshot.last_message,
                         sizeof(s_ai.snapshot.last_message),
                         "Connecting...");
    s_ai.snapshot.updated_at_ms = ai_service_now_ms();
    ai_service_unlock();

    ai_service_notify_event(AI_SERVICE_EVENT_THINKING);
}

void ai_service_begin_reconnect(uint32_t *generation)
{
    ai_service_lock();
    ++s_ai.generation;
    if (generation != NULL) {
        *generation = s_ai.generation;
    }
    s_ai.snapshot.turn_id[0] = '\0';
    s_ai.snapshot.reply_pcm_len = 0;
    ai_service_unlock();
}

void ai_service_begin_cancel(void)
{
    ai_service_lock();
    ++s_ai.generation;
    ai_service_unlock();
}

void ai_service_clear_turn_reply(void)
{
    ai_service_lock();
    s_ai.snapshot.turn_id[0] = '\0';
    s_ai.snapshot.reply_pcm_len = 0;
    ai_service_unlock();
}

void ai_service_begin_audio_turn(const char *message, uint32_t *generation)
{
    ai_service_lock();
    ++s_ai.generation;
    if (generation != NULL) {
        *generation = s_ai.generation;
    }
    ai_service_make_turn_id();
    s_ai.snapshot.state = AI_SERVICE_STATE_THINKING;
    s_ai.snapshot.last_error = ESP_OK;
    s_ai.snapshot.reply_pcm_len = 0;
    ai_service_copy_text(s_ai.snapshot.last_message,
                         sizeof(s_ai.snapshot.last_message),
                         message);
    s_ai.snapshot.updated_at_ms = ai_service_now_ms();
    ai_service_unlock();

    ai_service_notify_event(AI_SERVICE_EVENT_THINKING);
}

bool ai_service_update_audio_chunk(uint32_t generation,
                                   const char *session_id,
                                   const char *turn_id,
                                   bool require_turn,
                                   const char *text,
                                   size_t pcm_len)
{
    bool session_ok;
    bool turn_ok;
    bool current;

    ai_service_lock();
    session_ok = require_turn ?
                 (session_id != NULL &&
                  session_id[0] != '\0' &&
                  strcmp(session_id, s_ai.snapshot.session_id) == 0) :
                 (session_id == NULL ||
                  session_id[0] == '\0' ||
                  strcmp(session_id, s_ai.snapshot.session_id) == 0);
    turn_ok = !require_turn ||
              (turn_id != NULL &&
               turn_id[0] != '\0' &&
               s_ai.snapshot.turn_id[0] != '\0' &&
               strcmp(turn_id, s_ai.snapshot.turn_id) == 0);
    current = s_ai.snapshot.session_open &&
              s_ai.generation == generation &&
              session_ok &&
              turn_ok;
    if (current) {
        s_ai.snapshot.state = AI_SERVICE_STATE_SPEAKING;
        s_ai.snapshot.last_error = ESP_OK;
        s_ai.snapshot.reply_pcm_len = pcm_len;
        s_ai.snapshot.updated_at_ms = ai_service_now_ms();
        ai_service_copy_text(s_ai.snapshot.last_message,
                             sizeof(s_ai.snapshot.last_message),
                             text);
    }
    ai_service_unlock();
    return current;
}

void ai_service_publish_audio_reply(void)
{
    ai_service_notify_event(AI_SERVICE_EVENT_SPEAKING);
    ai_service_notify_event(AI_SERVICE_EVENT_REPLY_TEXT);
}

static bool ai_service_is_rx_worker_task(void)
{
    return s_ai.rx_worker != NULL && xTaskGetCurrentTaskHandle() == s_ai.rx_worker;
}

static bool ai_service_rx_is_receiving(void)
{
    bool receiving;

    ai_service_lock();
    receiving = s_ai.rx_receiving;
    ai_service_unlock();
    return receiving;
}

static void ai_service_disable_rx_worker(void)
{
    ai_service_lock();
    s_ai.rx_enabled = false;
    ai_service_unlock();

    if (s_ai.rx_worker != NULL) {
        xTaskNotifyGive(s_ai.rx_worker);
    }
}

void ai_service_cleanup_runtime(void)
{
    bool in_rx_worker = ai_service_is_rx_worker_task();

    ai_service_disable_rx_worker();
    if (in_rx_worker) {
        if (s_ai.client != NULL) {
            (void)ws_client_close(s_ai.client);
        }
        return;
    }

    /*
     * TX worker 负责销毁 WsClient；先等 RX worker 退出 recv，
     * 避免底层 websocket handle 在另一个 task 正在读取时被释放。
     */
    for (int i = 0; i < 600 && ai_service_rx_is_receiving(); ++i) {
        vTaskDelay(pdMS_TO_TICKS(10));
    }

    if (s_ai.client != NULL) {
        (void)ws_client_close(s_ai.client);
        ws_client_destroy(s_ai.client);
        s_ai.client = NULL;
    }
}

void ai_service_drain_pending_sr_events(void)
{
    ai_command_t kept[AI_SERVICE_COMMAND_QUEUE_LEN];
    size_t kept_count = 0;
    ai_command_t cmd = {0};

    if (s_ai.queue == NULL) {
        return;
    }

    while (xQueueReceive(s_ai.queue, &cmd, 0) == pdTRUE) {
        if (cmd.type == AI_CMD_SR_EVENT) {
            ai_service_free_command(&cmd);
            continue;
        }
        if (kept_count < AI_SERVICE_COMMAND_QUEUE_LEN) {
            kept[kept_count++] = cmd;
        } else {
            ai_service_free_command(&cmd);
        }
    }

    for (size_t i = 0; i < kept_count; ++i) {
        if (xQueueSend(s_ai.queue, &kept[i], 0) != pdTRUE) {
            ai_service_free_command(&kept[i]);
        }
    }
}

static esp_err_t post_command(ai_command_t *cmd)
{
    if (!s_ai.initialized || s_ai.queue == NULL) {
        ai_service_free_command(cmd);
        return ESP_ERR_INVALID_STATE;
    }

    /* 取消/结束必须抢在普通 turn 前面，保证按键退出优先响应。 */
    BaseType_t sent;
    if (cmd->type == AI_CMD_CANCEL || cmd->type == AI_CMD_END) {
        sent = xQueueSendToFront(s_ai.queue, cmd, pdMS_TO_TICKS(50));
    } else {
        sent = xQueueSend(s_ai.queue, cmd, pdMS_TO_TICKS(50));
    }

    if (sent != pdTRUE) {
        ai_service_free_command(cmd);
        return ESP_ERR_TIMEOUT;
    }

    return ESP_OK;
}

static uint32_t resolve_recv_watchdog_timeout_ms(uint32_t configured_ms)
{
    if (configured_ms == 0) {
        return AI_SERVICE_DEFAULT_RECV_WATCHDOG_TIMEOUT_MS;
    }
    if (configured_ms > AI_SERVICE_MAX_RECV_WATCHDOG_TIMEOUT_MS) {
        return AI_SERVICE_MAX_RECV_WATCHDOG_TIMEOUT_MS;
    }
    return configured_ms;
}

static void ai_service_on_sr_event(sr_service_event_t event, void *ctx)
{
    (void)ctx;

    ai_command_t cmd = {
        .type = AI_CMD_SR_EVENT,
        .sr_event = event,
    };

    esp_err_t ret = post_command(&cmd);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "drop SR event=%d err=%s", (int)event, esp_err_to_name(ret));
    }
}

void ai_service_config_init_defaults(ai_service_config_t *config)
{
    if (config == NULL) {
        return;
    }

    *config = (ai_service_config_t){
        .cloud_uri = AI_SERVICE_CLOUD_URI,
        .device_id = AI_SERVICE_DEVICE_ID,
        .recv_watchdog_timeout_ms = AI_SERVICE_DEFAULT_RECV_WATCHDOG_TIMEOUT_MS,
    };
}

esp_err_t ai_service_init(const ai_service_config_t *config)
{
    ai_service_config_t defaults;

    if (s_ai.initialized) {
        return ESP_OK;
    }

    if (config == NULL) {
        ai_service_config_init_defaults(&defaults);
        config = &defaults;
    }

    memset(&s_ai, 0, sizeof(s_ai));
    ai_service_copy_text(s_ai.cloud_uri, sizeof(s_ai.cloud_uri), config->cloud_uri);
    make_device_id(s_ai.device_id, sizeof(s_ai.device_id), config->device_id);
    s_ai.recv_watchdog_timeout_ms = resolve_recv_watchdog_timeout_ms(config->recv_watchdog_timeout_ms);
    s_ai.event_cb = config->event_cb;
    s_ai.event_ctx = config->event_ctx;

    s_ai.lock = xSemaphoreCreateMutex();
    if (s_ai.lock == NULL) {
        return ESP_ERR_NO_MEM;
    }

    s_ai.queue = xQueueCreate(AI_SERVICE_COMMAND_QUEUE_LEN, sizeof(ai_command_t));
    if (s_ai.queue == NULL) {
        return ESP_ERR_NO_MEM;
    }

    s_ai.snapshot.state = AI_SERVICE_STATE_IDLE;
    s_ai.snapshot.last_error = ESP_OK;
    s_ai.snapshot.updated_at_ms = ai_service_now_ms();
    s_ai.initialized = true;

    ESP_LOGI(TAG, "AIService init uri=%s device_id=%s",
             s_ai.cloud_uri[0] != '\0' ? s_ai.cloud_uri : "(not configured)",
             s_ai.device_id);
    return ESP_OK;
}

esp_err_t ai_service_start(void)
{
    esp_err_t ret;

    if (!s_ai.initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    if (s_ai.started) {
        return ESP_OK;
    }

    sr_service_config_t sr_config;
    sr_service_config_init_defaults(&sr_config);
    sr_config.start_active = false;
    /* 业务分段由 Cloud server-side endpointing 完成；设备侧 SR 只保留 WakeNet 和 stream PCM。 */
    sr_config.enable_vad = false;
    ret = sr_service_start(&sr_config, ai_service_on_sr_event, NULL);
    if (ret != ESP_OK) {
        return ret;
    }

    if (xTaskCreate(ai_service_worker_task,
                    "ai_tx",
                    AI_SERVICE_WORKER_STACK_SIZE,
                    NULL,
                    (UBaseType_t)AI_SERVICE_WORKER_PRIORITY,
                    &s_ai.worker) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    if (xTaskCreate(ai_service_rx_worker_task,
                    "ai_rx",
                    AI_SERVICE_RX_WORKER_STACK_SIZE,
                    NULL,
                    (UBaseType_t)AI_SERVICE_WORKER_PRIORITY,
                    &s_ai.rx_worker) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }

    s_ai.started = true;
    return ESP_OK;
}

esp_err_t ai_service_set_enabled(bool enabled)
{
    if (!s_ai.initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    if (enabled) {
        esp_err_t ret = sr_service_set_active(true);
        if (ret != ESP_OK) {
            return ret;
        }
    } else {
        (void)sr_service_set_active(false);
    }

    ai_service_lock();
    s_ai.run_enabled = enabled;
    ai_service_unlock();

    if (s_ai.worker != NULL) {
        xTaskNotifyGive(s_ai.worker);
    }
    if (s_ai.rx_worker != NULL) {
        xTaskNotifyGive(s_ai.rx_worker);
    }
    return ESP_OK;
}

esp_err_t ai_service_start_session(void)
{
    ai_command_t cmd = {
        .type = AI_CMD_START_SESSION,
    };

    if (!ai_service_worker_enabled()) {
        return ESP_ERR_INVALID_STATE;
    }

    return post_command(&cmd);
}

esp_err_t ai_service_stop_session(void)
{
    esp_err_t ret = ai_service_end();
    if (ret != ESP_OK) {
        return ret;
    }

    /* 本地先进入 inactive IDLE，旧 generation 的云端迟到结果会被丢弃。 */
    ai_service_begin_cancel();
    ai_service_clear_turn_reply();
    ai_service_set_state(AI_SERVICE_STATE_IDLE, false, ESP_OK, "", AI_SERVICE_EVENT_DONE);
    return ESP_OK;
}

esp_err_t ai_service_cancel(void)
{
    ai_command_t cmd = {
        .type = AI_CMD_CANCEL,
    };

    return post_command(&cmd);
}

esp_err_t ai_service_end(void)
{
    ai_command_t cmd = {
        .type = AI_CMD_END,
    };

    return post_command(&cmd);
}

esp_err_t ai_service_submit_pcm_turn(const void *pcm, size_t pcm_len, uint32_t duration_ms)
{
    ai_command_t cmd = {
        .type = AI_CMD_SUBMIT_PCM_TURN,
        .pcm_len = pcm_len,
        .duration_ms = duration_ms,
    };

    if (pcm == NULL || pcm_len == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    if (pcm_len > AI_SERVICE_MAX_UPLOAD_PCM_BYTES) {
        return ESP_ERR_INVALID_SIZE;
    }
    if (!ai_service_worker_enabled()) {
        return ESP_ERR_INVALID_STATE;
    }

    cmd.pcm = malloc(pcm_len);
    if (cmd.pcm == NULL) {
        return ESP_ERR_NO_MEM;
    }
    memcpy(cmd.pcm, pcm, pcm_len);

    return post_command(&cmd);
}

bool ai_service_session_is_open(void)
{
    bool session_open;

    ai_service_lock();
    session_open = s_ai.snapshot.session_open;
    ai_service_unlock();
    return session_open;
}

void ai_service_get_snapshot(ai_service_snapshot_t *out)
{
    if (out == NULL) {
        return;
    }

    ai_service_lock();
    *out = s_ai.snapshot;
    ai_service_unlock();
}

#ifdef AI_SERVICE_HOST_TEST
void ai_service_test_reset(void)
{
    ai_service_cleanup_runtime();
    memset(&s_ai, 0, sizeof(s_ai));
}

bool ai_service_test_step(uint32_t timeout_ms)
{
    ai_command_t cmd = {0};

    if (s_ai.queue == NULL ||
        xQueueReceive(s_ai.queue, &cmd, pdMS_TO_TICKS(timeout_ms)) != pdTRUE) {
        return false;
    }

    ai_service_worker_handle_command(&cmd);
    return true;
}
#endif
