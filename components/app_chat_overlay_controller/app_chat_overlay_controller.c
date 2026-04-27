#include "app_chat_overlay_controller.h"

#include "app_footer_bar.h"
#include "esp_log.h"

static const char *TAG = "chat_overlay";
static bool s_active;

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

bool app_chat_overlay_controller_handle_event(const app_event_t *event)
{
    if (event == NULL) {
        return false;
    }

    if (event->type == APP_EVENT_BOOT_CHAT) {
        s_active = true;
        app_footer_bar_set_ai_state(FOOTER_MODE_AI_LISTENING, "AI LISTENING...");
        ESP_LOGI(TAG, "AI footer listening");
        return true;
    }

    if (!s_active) {
        return false;
    }

    switch (event->type) {
    case APP_EVENT_BOOT_BACK:
        s_active = false;
        app_footer_bar_show_default();
        ESP_LOGI(TAG, "AI footer closed");
        return true;
    case APP_EVENT_BOOT_HOME:
        s_active = false;
        app_footer_bar_show_default();
        ESP_LOGI(TAG, "AI footer closed by home");
        return false;
    case APP_EVENT_AI_LISTENING:
        app_footer_bar_set_ai_state(FOOTER_MODE_AI_LISTENING, "AI LISTENING...");
        return true;
    case APP_EVENT_AI_UPLOADING:
        app_footer_bar_set_ai_state(FOOTER_MODE_AI_UPLOADING, "AI UPLOADING...");
        return true;
    case APP_EVENT_AI_THINKING:
        app_footer_bar_set_ai_state(FOOTER_MODE_AI_THINKING, "AI THINKING...");
        return true;
    case APP_EVENT_AI_SPEAKING:
        app_footer_bar_set_ai_state(FOOTER_MODE_AI_SPEAKING, "AI SPEAKING...");
        return true;
    case APP_EVENT_AI_ERROR:
        app_footer_bar_set_error("AI ERROR");
        return true;
    default:
        return false;
    }
}
