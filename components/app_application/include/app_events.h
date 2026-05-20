#pragma once

#include <stdint.h>

#include "button_service.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    APP_EVENT_NONE = 0,

    APP_EVENT_BUTTON,

    APP_EVENT_NAV_NEXT_PAGE,
    APP_EVENT_NAV_HOME,
    APP_EVENT_AI_ACTIVATE,

    APP_EVENT_PAGE_CHANGED,

    APP_EVENT_AI_IDLE,
    APP_EVENT_AI_LISTENING,
    APP_EVENT_AI_UPLOADING,
    APP_EVENT_AI_THINKING,
    APP_EVENT_AI_SPEAKING,
    APP_EVENT_AI_REPLY_TEXT,
    APP_EVENT_AI_DONE,
    APP_EVENT_AI_ERROR,
    APP_EVENT_AI_WAKE_WORD,
    APP_EVENT_AI_SPEECH_START,
    APP_EVENT_AI_SPEECH_END,
    APP_EVENT_AI_INTERRUPT,
    APP_EVENT_AI_SR_TIMEOUT,
    APP_EVENT_AI_SR_ERROR,

    APP_EVENT_AUDIO_PLAY_DONE,

    APP_EVENT_SENSOR_UPDATED,
    APP_EVENT_TIME_UPDATED,

    APP_EVENT_NETWORK_CONNECTED,
    APP_EVENT_NETWORK_DISCONNECTED,
    APP_EVENT_NETWORK_UPDATED,
} app_event_type_t;

typedef struct {
    app_event_type_t type;
    int64_t timestamp_ms;

    union {
        button_service_event_t button;
    } payload;

    void *data;
    int data_len;
} app_event_t;

const char *app_event_type_to_str(app_event_type_t type);

#ifdef __cplusplus
}
#endif
