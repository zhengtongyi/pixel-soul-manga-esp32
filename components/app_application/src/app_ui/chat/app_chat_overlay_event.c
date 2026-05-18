#include "app_chat_overlay_event.h"

#include "app_footer_bar.h"
#include "esp_log.h"

static const char *TAG = "chat_overlay";

static bool s_active;

static void open_ai_footer(const char *text)
{
    s_active = true;
    app_footer_bar_set_ai_state(FOOTER_MODE_AI_LISTENING,
                                text != NULL ? text : "LISTENING...");
}

static void close_ai_footer(const char *reason)
{
    if (!s_active) {
        return;
    }

    s_active = false;
    app_footer_bar_show_default();
    ESP_LOGI(TAG, "AI footer closed: %s", reason != NULL ? reason : "unknown");
}

esp_err_t app_chat_overlay_controller_init(void)
{
    s_active = false;
    ESP_LOGI(TAG, "chat overlay init ok");
    return ESP_OK;
}

bool app_chat_overlay_controller_is_active(void)
{
    return s_active;
}

void app_chat_overlay_controller_activate(void)
{
    open_ai_footer("LISTENING...");
    ESP_LOGI(TAG, "AI footer activated");
}

void app_chat_overlay_controller_close(void)
{
    close_ai_footer("close");
}

void app_chat_overlay_controller_show_idle(const char *text)
{
    s_active = true;
    app_footer_bar_set_ai_state(FOOTER_MODE_AI_IDLE,
                                text != NULL && text[0] != '\0' ? text : "AI IDLE");
}

void app_chat_overlay_controller_show_thinking(const char *text)
{
    s_active = true;
    app_footer_bar_set_ai_state(FOOTER_MODE_AI_THINKING,
                                text != NULL && text[0] != '\0' ? text : "THINKING...");
}

void app_chat_overlay_controller_show_speaking(const char *text)
{
    s_active = true;
    app_footer_bar_set_ai_state(FOOTER_MODE_AI_SPEAKING,
                                text != NULL && text[0] != '\0' ? text : "SPEAKING...");
}

void app_chat_overlay_controller_set_reply_text(const char *text)
{
    if (text == NULL || text[0] == '\0') {
        return;
    }

    s_active = true;
    app_footer_bar_set_ai_text(text);
}

void app_chat_overlay_controller_done(void)
{
    close_ai_footer("done");
}

void app_chat_overlay_controller_error(void)
{
    s_active = true;
    app_footer_bar_set_error("AI ERROR");
}

void app_chat_overlay_controller_show_error(const char *message)
{
    s_active = true;
    app_footer_bar_set_error(message != NULL && message[0] != '\0' ? message : "ERROR");
}
