#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "cloud_protocol.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define AI_SERVICE_MESSAGE_MAX_LEN             CLOUD_PROTOCOL_TEXT_MAX_LEN
#define AI_SERVICE_DEFAULT_THINKING_TIMEOUT_MS 60000U

typedef enum {
    AI_SERVICE_STATE_IDLE = 0,
    AI_SERVICE_STATE_THINKING,
    AI_SERVICE_STATE_LISTENING,
    AI_SERVICE_STATE_SPEAKING,
    AI_SERVICE_STATE_ERROR,
} ai_service_state_t;

typedef enum {
    AI_SERVICE_EVENT_IDLE = 0,
    AI_SERVICE_EVENT_LISTENING,
    AI_SERVICE_EVENT_THINKING,
    AI_SERVICE_EVENT_SPEAKING,
    AI_SERVICE_EVENT_REPLY_TEXT,
    AI_SERVICE_EVENT_DONE,
    AI_SERVICE_EVENT_ERROR,
} ai_service_event_t;

typedef struct {
    ai_service_state_t state;
    esp_err_t last_error;
    bool active;
    char session_id[CLOUD_PROTOCOL_ID_MAX_LEN];
    char turn_id[CLOUD_PROTOCOL_ID_MAX_LEN];
    char last_message[AI_SERVICE_MESSAGE_MAX_LEN];
    size_t reply_pcm_len;
    int64_t updated_at_ms;
} ai_service_snapshot_t;

typedef void (*ai_service_event_cb_t)(ai_service_event_t event, void *ctx);

typedef struct {
    const char *cloud_uri;
    const char *device_id;
    uint32_t thinking_timeout_ms;
    ai_service_event_cb_t event_cb;
    void *event_ctx;
} ai_service_config_t;

void ai_service_config_init_defaults(ai_service_config_t *config);
esp_err_t ai_service_init(const ai_service_config_t *config);
esp_err_t ai_service_start(void);

esp_err_t ai_service_activate(void);
esp_err_t ai_service_deactivate(void);
esp_err_t ai_service_cancel(void);
esp_err_t ai_service_end(void);
esp_err_t ai_service_submit_pcm_turn(const void *pcm, size_t pcm_len, uint32_t duration_ms);
esp_err_t ai_service_record_and_submit_turn(uint32_t duration_ms);
esp_err_t ai_service_record_hold_start(uint32_t max_duration_ms);
esp_err_t ai_service_record_hold_stop(void);

bool ai_service_is_active(void);
void ai_service_get_snapshot(ai_service_snapshot_t *out);

#ifdef AI_SERVICE_HOST_TEST
void ai_service_test_reset(void);
bool ai_service_test_step(uint32_t timeout_ms);
#endif

#ifdef __cplusplus
}
#endif
