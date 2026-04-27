#pragma once

#include <stdbool.h>

#include "app_event_bus.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t app_chat_overlay_controller_init(void);
bool app_chat_overlay_controller_handle_event(const app_event_t *event);
bool app_chat_overlay_controller_is_active(void);

#ifdef __cplusplus
}
#endif
