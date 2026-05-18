#include "app_ai_flow.h"

#include "app_chat_overlay_event.h"
#include "app_event_bus.h"
#include "esp_log.h"

static const char *TAG = "app_ai_flow";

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

static void submit_sr_turn_audio(const char *source)
{
    uint8_t *pcm = NULL;
    size_t pcm_len = 0;
    uint32_t duration_ms = 0;

    /* SRService 是唯一麦克风 owner；App 侧只取完整 turn 并交给 AIService。 */
    esp_err_t ret = sr_service_take_turn_audio(&pcm, &pcm_len, &duration_ms);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "take SR turn audio failed source=%s err=%s",
                 source != NULL ? source : "unknown",
                 esp_err_to_name(ret));
        return;
    }

    ret = ai_service_submit_pcm_turn(pcm, pcm_len, duration_ms);
    sr_service_release_turn_audio(pcm);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "submit SR turn failed source=%s err=%s",
                 source != NULL ? source : "unknown",
                 esp_err_to_name(ret));
        app_chat_overlay_controller_show_error("AI Busy");
    }
}

void app_ai_flow_activate(void)
{
    if (ai_service_is_active()) {
        return;
    }

    if (ai_service_activate() != ESP_OK) {
        app_chat_overlay_controller_show_error("AI Busy");
    }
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
        app_chat_overlay_controller_show_idle(snap.last_message);
        break;
    }

    case APP_EVENT_AI_LISTENING:
    case APP_EVENT_AI_SPEECH_START:
        app_chat_overlay_controller_activate();
        break;

    case APP_EVENT_AI_THINKING: {
        ai_service_snapshot_t snap;
        ai_service_get_snapshot(&snap);
        app_chat_overlay_controller_show_thinking(snap.last_message);
        break;
    }

    case APP_EVENT_AI_SPEAKING:
        app_chat_overlay_controller_show_speaking("SPEAKING...");
        break;

    case APP_EVENT_AI_REPLY_TEXT: {
        ai_service_snapshot_t snap;
        ai_service_get_snapshot(&snap);
        app_chat_overlay_controller_set_reply_text(snap.last_message);
        break;
    }

    case APP_EVENT_AI_DONE:
        app_chat_overlay_controller_done();
        break;

    case APP_EVENT_AI_ERROR: {
        ai_service_snapshot_t snap;
        ai_service_get_snapshot(&snap);
        app_chat_overlay_controller_show_error(snap.last_message);
        break;
    }

    case APP_EVENT_AI_SPEECH_END:
        submit_sr_turn_audio("speech_end");
        break;

    case APP_EVENT_AI_INTERRUPT:
        (void)ai_service_cancel();
        break;

    case APP_EVENT_AI_SR_TIMEOUT:
        submit_sr_turn_audio("timeout");
        break;

    case APP_EVENT_AI_SR_ERROR:
        app_chat_overlay_controller_show_error("SR Error");
        break;

    default:
        break;
    }
}
