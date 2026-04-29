#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    APP_EVENT_NONE = 0,

    APP_EVENT_KEY_SHORT,
    APP_EVENT_KEY_LONG,
    APP_EVENT_BOOT_NEXT_PAGE,
    APP_EVENT_BOOT_AI_CHAT,
    APP_EVENT_BOOT_HOME,
    APP_EVENT_AI_ACTIVATE,

    APP_EVENT_PAGE_CHANGED,

    APP_EVENT_AI_LISTENING,
    APP_EVENT_AI_UPLOADING,
    APP_EVENT_AI_THINKING,
    APP_EVENT_AI_SPEAKING,
    APP_EVENT_AI_REPLY_TEXT,
    APP_EVENT_AI_DONE,
    APP_EVENT_AI_ERROR,

    APP_EVENT_AUDIO_PLAY_DONE,

    APP_EVENT_SENSOR_UPDATED,

    APP_EVENT_NETWORK_CONNECTED,
    APP_EVENT_NETWORK_DISCONNECTED,
} app_event_type_t;

typedef struct {
    app_event_type_t type;
    int64_t timestamp_ms;
    /*
     * EventBus does not own this pointer and does not deep-copy payload data.
     * Use NULL, static storage, or objects whose lifetime outlives delivery.
     * Do not pass stack addresses across tasks. Upgrade to fixed payload fields
     * before using events for chat text or other cross-task dynamic data.
     */
    void *data;
    int data_len;
} app_event_t;

esp_err_t app_event_bus_init(void);
esp_err_t app_event_bus_post(const app_event_t *event);
bool app_event_bus_receive(app_event_t *event, uint32_t timeout_ms);
const char *app_event_type_to_str(app_event_type_t type);

#ifdef __cplusplus
}
#endif
