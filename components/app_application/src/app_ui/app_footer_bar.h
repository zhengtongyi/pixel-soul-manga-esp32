#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "app_types.h"
#include "esp_err.h"
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    FOOTER_MODE_DEFAULT = 0,
    FOOTER_MODE_AI_IDLE,
    FOOTER_MODE_AI_LISTENING,
    FOOTER_MODE_AI_UPLOADING,
    FOOTER_MODE_AI_THINKING,
    FOOTER_MODE_AI_SPEAKING,
    FOOTER_MODE_AI_TEXT_SCROLL,
    FOOTER_MODE_AI_DONE,
    FOOTER_MODE_AI_ERROR,
} footer_mode_t;

esp_err_t app_footer_bar_create(lv_obj_t *parent);
void app_footer_bar_set_page(app_page_t page);
void app_footer_bar_show_default(void);
void app_footer_bar_set_ai_state(footer_mode_t mode, const char *text);
void app_footer_bar_set_ai_text(const char *display_text);
void app_footer_bar_set_error(const char *error_text);
bool app_footer_bar_is_ai_active(void);
void app_footer_bar_tick(uint32_t now_ms);

#ifdef __cplusplus
}
#endif
