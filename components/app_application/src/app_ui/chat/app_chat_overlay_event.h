#pragma once

#include <stdbool.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t app_chat_overlay_controller_init(void);
bool app_chat_overlay_controller_is_active(void);

void app_chat_overlay_controller_activate(void);
void app_chat_overlay_controller_close(void);
void app_chat_overlay_controller_show_idle(const char *text);
void app_chat_overlay_controller_show_thinking(const char *text);
void app_chat_overlay_controller_show_speaking(const char *text);
void app_chat_overlay_controller_set_reply_text(const char *text);
void app_chat_overlay_controller_done(void);
void app_chat_overlay_controller_error(void);
void app_chat_overlay_controller_show_error(const char *message);

#ifdef __cplusplus
}
#endif
