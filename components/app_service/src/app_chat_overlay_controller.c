#include "app_chat_overlay_controller.h"

#include "app_footer_bar.h"
#include "esp_log.h"
#include "esp_timer.h"

static const char *TAG = "chat_overlay";

#define MOCK_STEP_DELAY_MS   700
#define MOCK_RESULT_DELAY_MS 1200
#define MOCK_ERROR_DELAY_MS  1200

static bool s_active;
static bool s_error_pending_close;
static esp_timer_handle_t s_mock_timer;
static app_event_type_t s_next_mock_event = APP_EVENT_NONE;
static const char s_mock_reply_text[] = "记得带伞";

static esp_err_t post_overlay_event(app_event_type_t type, void *data, int data_len)
{
    app_event_t event = {
        .type = type,
        .data = data,
        .data_len = data_len,
    };

    return app_event_bus_post(&event);
}

static void schedule_mock_event(app_event_type_t type, uint32_t delay_ms)
{
    if (s_mock_timer == NULL || type == APP_EVENT_NONE) {
        return;
    }

    s_next_mock_event = type;
    (void)esp_timer_stop(s_mock_timer);
    esp_err_t ret = esp_timer_start_once(s_mock_timer, (uint64_t)delay_ms * 1000);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "schedule mock event failed: %s", esp_err_to_name(ret));
    }
}

static void stop_mock_timer(void)
{
    if (s_mock_timer != NULL) {
        (void)esp_timer_stop(s_mock_timer);
    }
    s_next_mock_event = APP_EVENT_NONE;
}

static void mock_timer_cb(void *arg)
{
    (void)arg;

    const app_event_type_t type = s_next_mock_event;
    s_next_mock_event = APP_EVENT_NONE;

    if (type == APP_EVENT_AI_REPLY_TEXT) {
        (void)post_overlay_event(type, (void *)s_mock_reply_text, sizeof(s_mock_reply_text));
        return;
    }

    if (type != APP_EVENT_NONE) {
        (void)post_overlay_event(type, NULL, 0);
    }
}

static void open_ai_footer(void)
{
    stop_mock_timer();
    s_active = true;
    s_error_pending_close = false;
    app_footer_bar_set_ai_state(FOOTER_MODE_AI_LISTENING, "LISTENING...");
    schedule_mock_event(APP_EVENT_AI_UPLOADING, MOCK_STEP_DELAY_MS);
    ESP_LOGI(TAG, "AI footer activated");
}

static void close_ai_footer(const char *reason)
{
    stop_mock_timer();
    s_active = false;
    s_error_pending_close = false;
    app_footer_bar_show_default();
    ESP_LOGI(TAG, "AI footer closed: %s", reason != NULL ? reason : "unknown");
}

esp_err_t app_chat_overlay_controller_init(void)
{
    s_active = false;
    s_error_pending_close = false;

    if (s_mock_timer == NULL) {
        const esp_timer_create_args_t timer_args = {
            .callback = mock_timer_cb,
            .name = "ai_mock",
        };

        esp_err_t ret = esp_timer_create(&timer_args, &s_mock_timer);
        if (ret != ESP_OK) {
            ESP_LOGE(TAG, "create mock timer failed: %s", esp_err_to_name(ret));
            return ret;
        }
    }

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

    if (event->type == APP_EVENT_BOOT_AI_CHAT || event->type == APP_EVENT_AI_ACTIVATE) {
        open_ai_footer();
        return true;
    }

    if (!s_active) {
        return false;
    }

    switch (event->type) {
    case APP_EVENT_BOOT_NEXT_PAGE:
        close_ai_footer("boot next page");
        return true;
    case APP_EVENT_BOOT_HOME:
        close_ai_footer("boot home");
        return false;
    case APP_EVENT_AI_LISTENING:
        app_footer_bar_set_ai_state(FOOTER_MODE_AI_LISTENING, "LISTENING...");
        schedule_mock_event(APP_EVENT_AI_UPLOADING, MOCK_STEP_DELAY_MS);
        return true;
    case APP_EVENT_AI_UPLOADING:
        app_footer_bar_set_ai_state(FOOTER_MODE_AI_UPLOADING, "UPLOADING...");
        schedule_mock_event(APP_EVENT_AI_THINKING, MOCK_STEP_DELAY_MS);
        return true;
    case APP_EVENT_AI_THINKING:
        app_footer_bar_set_ai_state(FOOTER_MODE_AI_THINKING, "THINKING...");
        schedule_mock_event(APP_EVENT_AI_SPEAKING, MOCK_STEP_DELAY_MS);
        return true;
    case APP_EVENT_AI_SPEAKING:
        app_footer_bar_set_ai_state(FOOTER_MODE_AI_SPEAKING, "SPEAKING...");
        schedule_mock_event(APP_EVENT_AI_REPLY_TEXT, MOCK_STEP_DELAY_MS);
        return true;
    case APP_EVENT_AI_REPLY_TEXT:
        app_footer_bar_set_ai_text(event->data != NULL ? (const char *)event->data : s_mock_reply_text);
        schedule_mock_event(APP_EVENT_AI_DONE, MOCK_RESULT_DELAY_MS);
        return true;
    case APP_EVENT_AI_DONE:
        if (s_error_pending_close) {
            close_ai_footer("error timeout");
        } else {
            app_footer_bar_set_ai_state(FOOTER_MODE_AI_DONE, "DONE");
        }
        return true;
    case APP_EVENT_AI_ERROR:
        s_error_pending_close = true;
        app_footer_bar_set_error("AI ERROR");
        schedule_mock_event(APP_EVENT_AI_DONE, MOCK_ERROR_DELAY_MS);
        return true;
    default:
        return false;
    }
}
