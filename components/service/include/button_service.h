#pragma once

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    BUTTON_ID_NONE = 0,
    BUTTON_ID_KEY,
    BUTTON_ID_BOOT,
} button_id_t;

typedef enum {
    BUTTON_ACTION_NONE = 0,
    BUTTON_ACTION_PRESS_DOWN,
    BUTTON_ACTION_SINGLE_CLICK,
    BUTTON_ACTION_DOUBLE_CLICK,
    BUTTON_ACTION_LONG_PRESS,
    BUTTON_ACTION_LONG_HOLD,
    BUTTON_ACTION_LONG_RELEASE,
    BUTTON_ACTION_VERY_LONG_PRESS,
} button_action_t;

typedef struct {
    button_id_t id;
    button_action_t action;
} button_service_event_t;

typedef void (*button_service_event_cb_t)(const button_service_event_t *event, void *ctx);

esp_err_t button_service_init(button_service_event_cb_t event_cb, void *ctx);
const char *button_action_to_str(button_action_t action);
const char *button_id_to_str(button_id_t id);

#ifdef __cplusplus
}
#endif
