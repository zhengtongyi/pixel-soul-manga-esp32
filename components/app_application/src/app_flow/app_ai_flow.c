#include "app_ai_flow.h"

#include "app_data_flow.h"
#include "app_event_bus.h"
#include "app_ui.h"
#include "esp_log.h"
#include "esp_timer.h"

#include <stdio.h>
#include <string.h>

static const char *TAG = "app_ai_flow";

#define APP_AI_MIN_UPLOAD_DURATION_MS 500U

static int64_t app_ai_now_ms(void)
{
    return esp_timer_get_time() / 1000;
}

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

    ESP_LOGI(TAG, "AI event=%d state=%d active=%d err=%s reply_pcm_len=%u message=\"%.96s\"",
             (int)ai_event,
             (int)snap.state,
             snap.active ? 1 : 0,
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

static void submit_sr_turn_audio(const char *source)
{
    uint8_t *pcm = NULL;
    size_t pcm_len = 0;
    uint32_t duration_ms = 0;
    int64_t submit_started_ms = app_ai_now_ms();

    ESP_LOGI(TAG,
             "submit SR turn begin source=%s",
             source != NULL ? source : "unknown");

    /* SRService 是唯一麦克风 owner；App 侧只取完整 turn 并交给 AIService。 */
    esp_err_t ret = sr_service_take_turn_audio(&pcm, &pcm_len, &duration_ms);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "take SR turn audio failed source=%s err=%s",
                 source != NULL ? source : "unknown",
                 esp_err_to_name(ret));
        if (source != NULL && strcmp(source, "timeout") == 0) {
            (void)ai_service_deactivate();
        }
        return;
    }

    /* 上传前丢弃极短 turn，优先挡住键盘声这类瞬态误触发。 */
    if (duration_ms < APP_AI_MIN_UPLOAD_DURATION_MS) {
        ESP_LOGI(TAG,
                 "drop short SR turn source=%s duration_ms=%u bytes=%u",
                 source != NULL ? source : "unknown",
                 (unsigned)duration_ms,
                 (unsigned)pcm_len);
        sr_service_release_turn_audio(pcm);
        return;
    }

    ret = ai_service_submit_pcm_turn(pcm, pcm_len, duration_ms);
    ESP_LOGI(TAG,
             "submit SR turn source=%s duration_ms=%u bytes=%u ret=%s elapsed_ms=%lld",
             source != NULL ? source : "unknown",
             (unsigned)duration_ms,
             (unsigned)pcm_len,
             esp_err_to_name(ret),
             (long long)(app_ai_now_ms() - submit_started_ms));
    sr_service_release_turn_audio(pcm);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "submit SR turn failed source=%s err=%s",
                 source != NULL ? source : "unknown",
                 esp_err_to_name(ret));
        show_footer_error("AI Busy");
    }
}

void app_ai_flow_activate(void)
{
    if (ai_service_is_active()) {
        return;
    }

    if (ai_service_activate() != ESP_OK) {
        show_footer_error("AI Busy");
    }
}

void app_ai_flow_deactivate(void)
{
    /* BOOT 退出要先本地收口 UI/SR，远端 end 由 AIService worker 异步完成。 */
    (void)sr_service_set_playback_active(false);
    (void)sr_service_set_ai_state(AI_SERVICE_STATE_IDLE);

    esp_err_t ret = ai_service_deactivate();
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "deactivate AI failed: %s", esp_err_to_name(ret));
    }

    show_footer_page_hints();
    app_data_flow_refresh_runtime_status();
}

void app_ai_flow_on_ai_service_event(ai_service_event_t ai_event)
{
    log_ai_service_event(ai_event);

    /* AIService 事件先同步 SR 抑制/状态，再投递给 App 事件循环更新 UI。 */
    switch (ai_event) {
    case AI_SERVICE_EVENT_IDLE:
        (void)sr_service_set_playback_active(false);
        (void)sr_service_set_ai_state(AI_SERVICE_STATE_IDLE);
        post_app_event(APP_EVENT_AI_IDLE);
        break;
    case AI_SERVICE_EVENT_LISTENING:
        (void)sr_service_set_playback_active(false);
        (void)sr_service_set_ai_state(AI_SERVICE_STATE_LISTENING);
        post_app_event(APP_EVENT_AI_LISTENING);
        break;
    case AI_SERVICE_EVENT_THINKING:
        (void)sr_service_set_ai_state(AI_SERVICE_STATE_THINKING);
        post_app_event(APP_EVENT_AI_THINKING);
        break;
    case AI_SERVICE_EVENT_SPEAKING:
        (void)sr_service_set_ai_state(AI_SERVICE_STATE_SPEAKING);
        (void)sr_service_set_playback_active(true);
        post_app_event(APP_EVENT_AI_SPEAKING);
        break;
    case AI_SERVICE_EVENT_REPLY_TEXT:
        post_app_event(APP_EVENT_AI_REPLY_TEXT);
        break;
    case AI_SERVICE_EVENT_DONE:
        (void)sr_service_set_playback_active(false);
        (void)sr_service_set_ai_state(AI_SERVICE_STATE_IDLE);
        post_app_event(APP_EVENT_AI_DONE);
        break;
    case AI_SERVICE_EVENT_ERROR:
        (void)sr_service_set_playback_active(false);
        (void)sr_service_set_ai_state(AI_SERVICE_STATE_ERROR);
        post_app_event(APP_EVENT_AI_ERROR);
        break;
    default:
        break;
    }
}

void app_ai_flow_on_sr_service_event(sr_service_event_t sr_event)
{
    switch (sr_event) {
    case SR_SERVICE_EVENT_WAKE_WORD:
        post_app_event(APP_EVENT_AI_ACTIVATE);
        break;
    case SR_SERVICE_EVENT_SPEECH_START:
        post_app_event(APP_EVENT_AI_SPEECH_START);
        break;
    case SR_SERVICE_EVENT_SPEECH_END:
        post_app_event(APP_EVENT_AI_SPEECH_END);
        break;
    case SR_SERVICE_EVENT_INTERRUPT:
        post_app_event(APP_EVENT_AI_INTERRUPT);
        break;
    case SR_SERVICE_EVENT_TIMEOUT:
        post_app_event(APP_EVENT_AI_SR_TIMEOUT);
        break;
    case SR_SERVICE_EVENT_ERROR:
        post_app_event(APP_EVENT_AI_SR_ERROR);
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
    case APP_EVENT_AI_WAKE_WORD:
        app_ai_flow_activate();
        break;

    case APP_EVENT_AI_IDLE: {
        ai_service_snapshot_t snap;
        ai_service_get_snapshot(&snap);
        show_footer_status(snap.last_message, snap.active ? "AI Ready" : "AI Idle");
        app_data_flow_refresh_runtime_status();
        break;
    }

    case APP_EVENT_AI_LISTENING:
    case APP_EVENT_AI_SPEECH_START:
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

    case APP_EVENT_AI_SPEECH_END:
        ESP_LOGI(TAG, "speech_end event: submit SR turn");
        submit_sr_turn_audio("speech_end");
        break;

    case APP_EVENT_AI_INTERRUPT:
        (void)ai_service_cancel();
        break;

    case APP_EVENT_AI_SR_TIMEOUT:
        submit_sr_turn_audio("timeout");
        break;

    case APP_EVENT_AI_SR_ERROR:
        show_footer_error("SR Error");
        app_data_flow_refresh_runtime_status();
        break;

    default:
        break;
    }
}

void app_ai_flow_poll(void)
{
}
