#include "app_chat_overlay_controller.h"

#include "app_footer_bar.h"
#include "esp_log.h"
#include "esp_timer.h"

static const char *TAG = "chat_overlay";

#define MOCK_STEP_DELAY_MS   700
#define MOCK_RESULT_DELAY_MS 1200
#define MOCK_ERROR_DELAY_MS  1200

typedef enum {
    MOCK_STEP_NONE = 0,
    MOCK_STEP_UPLOADING,
    MOCK_STEP_THINKING,
    MOCK_STEP_SPEAKING,
    MOCK_STEP_REPLY_TEXT,
    MOCK_STEP_DONE,
} mock_step_t;

static bool s_active;
static bool s_error_pending_close;
static esp_timer_handle_t s_mock_timer;
static mock_step_t s_next_mock_step = MOCK_STEP_NONE;
static const char s_mock_reply_text[] = "记得带伞";

static void schedule_mock_step(mock_step_t step, uint32_t delay_ms)
{
    if (s_mock_timer == NULL || step == MOCK_STEP_NONE) {
        return;
    }

    s_next_mock_step = step;
    (void)esp_timer_stop(s_mock_timer);
    esp_err_t ret = esp_timer_start_once(s_mock_timer, (uint64_t)delay_ms * 1000);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "schedule mock step failed: %s", esp_err_to_name(ret));
    }
}

static void close_ai_footer(const char *reason);

static void stop_mock_timer(void)
{
    if (s_mock_timer != NULL) {
        (void)esp_timer_stop(s_mock_timer);
    }
    s_next_mock_step = MOCK_STEP_NONE;
}

static void mock_timer_cb(void *arg)
{
    (void)arg;

    const mock_step_t step = s_next_mock_step;
    s_next_mock_step = MOCK_STEP_NONE;

    switch (step) {
    case MOCK_STEP_UPLOADING:
        app_footer_bar_set_ai_state(FOOTER_MODE_AI_UPLOADING, "UPLOADING...");
        schedule_mock_step(MOCK_STEP_THINKING, MOCK_STEP_DELAY_MS);
        break;
    case MOCK_STEP_THINKING:
        app_footer_bar_set_ai_state(FOOTER_MODE_AI_THINKING, "THINKING...");
        schedule_mock_step(MOCK_STEP_SPEAKING, MOCK_STEP_DELAY_MS);
        break;
    case MOCK_STEP_SPEAKING:
        app_footer_bar_set_ai_state(FOOTER_MODE_AI_SPEAKING, "SPEAKING...");
        schedule_mock_step(MOCK_STEP_REPLY_TEXT, MOCK_STEP_DELAY_MS);
        break;
    case MOCK_STEP_REPLY_TEXT:
        app_footer_bar_set_ai_text(s_mock_reply_text);
        schedule_mock_step(MOCK_STEP_DONE, MOCK_RESULT_DELAY_MS);
        break;
    case MOCK_STEP_DONE:
        if (s_error_pending_close) {
            close_ai_footer("error timeout");
        } else {
            app_footer_bar_set_ai_state(FOOTER_MODE_AI_DONE, "DONE");
        }
        break;
    default:
        break;
    }
}

static void open_ai_footer(void)
{
    stop_mock_timer();
    s_active = true;
    s_error_pending_close = false;
    app_footer_bar_set_ai_state(FOOTER_MODE_AI_LISTENING, "LISTENING...");
    schedule_mock_step(MOCK_STEP_UPLOADING, MOCK_STEP_DELAY_MS);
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

void app_chat_overlay_controller_activate(void)
{
    open_ai_footer();
}

void app_chat_overlay_controller_close(void)
{
    if (!s_active) {
        return;
    }
    close_ai_footer("close");
}

void app_chat_overlay_controller_set_reply_text(const char *text)
{
    if (text == NULL) {
        return;
    }
    app_footer_bar_set_ai_text(text);
}

void app_chat_overlay_controller_done(void)
{
    if (!s_active) {
        return;
    }
    if (s_error_pending_close) {
        close_ai_footer("error timeout");
    } else {
        app_footer_bar_set_ai_state(FOOTER_MODE_AI_DONE, "DONE");
    }
}

void app_chat_overlay_controller_error(void)
{
    if (!s_active) {
        return;
    }
    s_error_pending_close = true;
    app_footer_bar_set_error("AI ERROR");
    schedule_mock_step(MOCK_STEP_DONE, MOCK_ERROR_DELAY_MS);
}

void app_chat_overlay_controller_show_error(const char *message)
{
    stop_mock_timer();
    s_active = true;
    s_error_pending_close = true;
    app_footer_bar_set_error(message != NULL ? message : "ERROR");
    schedule_mock_step(MOCK_STEP_DONE, MOCK_ERROR_DELAY_MS);
}
