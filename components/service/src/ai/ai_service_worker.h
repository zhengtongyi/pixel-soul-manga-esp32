#pragma once

#include "ai_service.h"
#include "cloud_protocol.h"
#include "esp_err.h"
#include "sr_service.h"
#include "ws_client.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define AI_SERVICE_HELLO_TIMEOUT_MS       15000U
#define AI_SERVICE_QUEUE_WAIT_MS          1000U
#define AI_SERVICE_TX_POLL_MS             10U
#define AI_SERVICE_TX_IDLE_WAIT_MS        250U
#define AI_SERVICE_COMMAND_QUEUE_LEN      8U
#define AI_SERVICE_WORKER_STACK_SIZE      12288U
#define AI_SERVICE_RX_WORKER_STACK_SIZE   12288U
#define AI_SERVICE_WORKER_PRIORITY        5U
#define AI_SERVICE_RECONNECT_MAX_ATTEMPTS 3U
#define AI_SERVICE_WAKE_TAIL_GUARD_MS     200U
#define AI_SERVICE_RECV_POLL_TIMEOUT_MS   250U
#define AI_SERVICE_RECV_WATCHDOG_REASON   "device_recv_watchdog_timeout"

#define AI_SERVICE_FLOW_DONE          ((esp_err_t)0x7101)
#define AI_SERVICE_RECONNECT_REQUIRED ((esp_err_t)0x7102)

typedef enum {
    AI_CMD_START_SESSION = 0,
    AI_CMD_SUBMIT_PCM_TURN,
    AI_CMD_SR_EVENT,
    AI_CMD_CANCEL,
    AI_CMD_END,
} ai_command_type_t;

typedef struct {
    ai_command_type_t type;
    uint8_t *pcm;
    size_t pcm_len;
    uint32_t duration_ms;
    sr_service_event_t sr_event;
} ai_command_t;

typedef struct {
    ai_service_snapshot_t snapshot;
    char cloud_uri[WS_CLIENT_URI_MAX_LEN];
    char device_id[CLOUD_PROTOCOL_DEVICE_ID_MAX_LEN];
    ai_service_event_cb_t event_cb;
    void *event_ctx;
    QueueHandle_t queue;
    TaskHandle_t worker;
    TaskHandle_t rx_worker;
    SemaphoreHandle_t lock;
    ws_client_t *client;
    char stream_id[CLOUD_PROTOCOL_ID_MAX_LEN];
    uint32_t recv_watchdog_timeout_ms;
    uint32_t session_counter;
    uint32_t turn_counter;
    uint32_t stream_counter;
    uint32_t generation;
    uint32_t stream_generation;
    bool initialized;
    bool started;
    bool run_enabled;
    bool rx_enabled;
    bool rx_receiving;
    bool stream_active;
} ai_service_ctx_t;

extern ai_service_ctx_t s_ai;

int64_t ai_service_now_ms(void);
void ai_service_lock(void);
void ai_service_unlock(void);
void ai_service_copy_text(char *dst, size_t dst_size, const char *src);
void ai_service_notify_event(ai_service_event_t event);
void ai_service_set_state(ai_service_state_t state,
                          bool session_open,
                          esp_err_t error,
                          const char *message,
                          ai_service_event_t event);
void ai_service_set_error(const char *message, esp_err_t error);
void ai_service_set_connecting_state(void);
void ai_service_set_listening_state(void);
void ai_service_begin_audio_turn(const char *message, uint32_t *generation);
void ai_service_begin_session(uint32_t *generation);
void ai_service_begin_reconnect(uint32_t *generation);
void ai_service_begin_cancel(void);
void ai_service_clear_turn_reply(void);
void ai_service_make_session_id(void);
void ai_service_make_turn_id(void);
void ai_service_cleanup_runtime(void);
void ai_service_free_command(ai_command_t *cmd);
void ai_service_copy_session_id(char *out, size_t out_size);
void ai_service_copy_turn_id(char *out, size_t out_size);
bool ai_service_session_matches_optional(const char *session_id);
bool ai_service_session_matches_required(const char *session_id);
bool ai_service_turn_matches_required(const char *turn_id);
bool ai_service_is_current_active(uint32_t generation);
bool ai_service_worker_enabled(void);
bool ai_service_can_submit_turn(ai_service_state_t *state, bool *session_open);
bool ai_service_can_report_flow_error(void);
void ai_service_drain_pending_sr_events(void);
uint32_t ai_service_current_generation(void);
bool ai_service_update_audio_chunk(uint32_t generation,
                                   const char *session_id,
                                   const char *turn_id,
                                   bool require_turn,
                                   const char *text,
                                   size_t pcm_len);
void ai_service_publish_audio_reply(void);

void ai_service_worker_task(void *arg);
void ai_service_rx_worker_task(void *arg);
void ai_service_worker_handle_command(ai_command_t *cmd);

#ifdef __cplusplus
}
#endif
