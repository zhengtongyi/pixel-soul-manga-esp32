#include "app_ai_flow.h"

#include "app_data_flow.h"
#include "app_event_bus.h"
#include "app_ui.h"
#include "esp_log.h"

#include <stdio.h>

static const char *TAG = "app_ai_flow";

static bool s_app_ai_active;

static void post_app_event(app_event_type_t type)
{
    app_event_t event = {
        .type = type,
    };

    esp_err_t ret = app_event_bus_post(&event);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "post event failed: %s", esp_err_to_name(ret));
    }
}

static void log_ai_service_event(ai_service_event_t ai_event)
{
    ai_service_snapshot_t snap;
    ai_service_get_snapshot(&snap);

    ESP_LOGI(TAG, "AI event=%d state=%d session_open=%d err=%s reply_pcm_len=%u message=\"%.96s\"",
             (int)ai_event,
             (int)snap.state,
             snap.session_open ? 1 : 0,
             esp_err_to_name(snap.last_error),
             (unsigned)snap.reply_pcm_len,
             snap.last_message);
}

static void copy_footer_text(app_footer_model_t *model, const char *text, const char *fallback)
{
    if (model == NULL) {
        return;
    }

    snprintf(model->text,
             sizeof(model->text),
             "%s",
             (text != NULL && text[0] != '\0') ? text : fallback);
}

static void show_footer_status(const char *text, const char *fallback)
{
    app_footer_model_t model = {
        .mode = APP_FOOTER_MODE_AI_STATUS,
    };
    copy_footer_text(&model, text, fallback);
    app_ui_set_footer_model(&model);
}

static void show_footer_reply(const char *text)
{
    app_footer_model_t model = {
        .mode = APP_FOOTER_MODE_AI_REPLY,
    };
    copy_footer_text(&model, text, "");
    app_ui_set_footer_model(&model);
}

static void show_footer_error(const char *text)
{
    app_footer_model_t model = {
        .mode = APP_FOOTER_MODE_AI_ERROR,
    };
    copy_footer_text(&model, text, "AI Error");
    app_ui_set_footer_model(&model);
}

static void show_footer_page_hints(void)
{
    app_footer_model_t model = {
        .mode = APP_FOOTER_MODE_PAGE_HINTS,
    };
    app_ui_set_footer_model(&model);
}

void app_ai_flow_activate(void)
{
    if (s_app_ai_active) {
        return;
    }

    s_app_ai_active = true;
    esp_err_t ret = ai_service_set_enabled(true);
    if (ret != ESP_OK) {
        s_app_ai_active = false;
        (void)ai_service_set_enabled(false);
        show_footer_error("AI Busy");
        return;
    }

    show_footer_status("请说：你好小智", "AI Ready");
    app_data_flow_refresh_runtime_status();
}

void app_ai_flow_deactivate(void)
{
    /* BOOT 退出只表达产品意图；SR/播放/连接由 AIService 内部串行收口。 */
    s_app_ai_active = false;

    esp_err_t ret = ai_service_set_enabled(false);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "deactivate AI failed: %s", esp_err_to_name(ret));
    }

    show_footer_page_hints();
    app_data_flow_refresh_runtime_status();
}

bool app_ai_flow_is_active(void)
{
    return s_app_ai_active;
}

void app_ai_flow_on_ai_service_event(ai_service_event_t ai_event)
{
    log_ai_service_event(ai_event);

    /* AIService 事件只负责驱动 App 事件循环更新 UI，SR 已由 AIService 内部消费。 */
    switch (ai_event) {
    case AI_SERVICE_EVENT_IDLE:
        post_app_event(APP_EVENT_AI_IDLE);
        break;
    case AI_SERVICE_EVENT_LISTENING:
        post_app_event(APP_EVENT_AI_LISTENING);
        break;
    case AI_SERVICE_EVENT_THINKING:
        post_app_event(APP_EVENT_AI_THINKING);
        break;
    case AI_SERVICE_EVENT_SPEAKING:
        post_app_event(APP_EVENT_AI_SPEAKING);
        break;
    case AI_SERVICE_EVENT_REPLY_TEXT:
        post_app_event(APP_EVENT_AI_REPLY_TEXT);
        break;
    case AI_SERVICE_EVENT_DONE:
        s_app_ai_active = false;
        (void)ai_service_set_enabled(false);
        post_app_event(APP_EVENT_AI_DONE);
        break;
    case AI_SERVICE_EVENT_ERROR:
        s_app_ai_active = false;
        (void)ai_service_set_enabled(false);
        post_app_event(APP_EVENT_AI_ERROR);
        break;
    default:
        break;
    }
}

void app_ai_flow_handle_event(app_event_type_t type)
{
    /* 这里集中解释 SR/AI 事件的产品语义，Service 与 UI 都不直接承载策略。 */
    switch (type) {
    case APP_EVENT_AI_ACTIVATE:
        app_ai_flow_activate();
        break;

    case APP_EVENT_AI_IDLE: {
        ai_service_snapshot_t snap;
        ai_service_get_snapshot(&snap);
        show_footer_status(snap.last_message, snap.session_open ? "AI Ready" : "AI Idle");
        app_data_flow_refresh_runtime_status();
        break;
    }

    case APP_EVENT_AI_LISTENING:
        show_footer_status("Listening...", "Listening...");
        app_data_flow_refresh_runtime_status();
        break;

    case APP_EVENT_AI_THINKING: {
        ai_service_snapshot_t snap;
        ai_service_get_snapshot(&snap);
        show_footer_status(snap.last_message, "Thinking...");
        app_data_flow_refresh_runtime_status();
        break;
    }

    case APP_EVENT_AI_SPEAKING: {
        ai_service_snapshot_t snap;
        ai_service_get_snapshot(&snap);
        show_footer_reply(snap.last_message);
        app_data_flow_refresh_runtime_status();
        break;
    }

    case APP_EVENT_AI_REPLY_TEXT: {
        ai_service_snapshot_t snap;
        ai_service_get_snapshot(&snap);
        show_footer_reply(snap.last_message);
        app_data_flow_refresh_runtime_status();
        break;
    }

    case APP_EVENT_AI_DONE:
        show_footer_page_hints();
        app_data_flow_refresh_runtime_status();
        break;

    case APP_EVENT_AI_ERROR: {
        ai_service_snapshot_t snap;
        ai_service_get_snapshot(&snap);
        show_footer_error(snap.last_message);
        app_data_flow_refresh_runtime_status();
        break;
    }

    case APP_EVENT_AI_INTERRUPT:
        (void)ai_service_cancel();
        break;

    default:
        break;
    }
}

void app_ai_flow_poll(void)
{
}
