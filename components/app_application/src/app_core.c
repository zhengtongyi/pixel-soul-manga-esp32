#include "app_core.h"

#include "app_application.h"
#include "app_chat_overlay_event.h"
#include "display_service.h"
#include "app_event_bus.h"
#include "app_page_manager.h"
#include "app_types.h"
#include "app_ui.h"
#include "ai_service.h"
#include "audio_service.h"
#include "button_service.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "i2c_bus.h"
#include "network_service.h"
#include "sensor_service.h"
#include "sr_service.h"
#include "time_service.h"

static const char *TAG = "app_core";

#define APP_CORE_AI_RECORD_DURATION_MS 3000U

static void refresh_data_bound_page(void);
static void dispatch_event(const app_event_t *event);
static void dispatch_button_event(const button_service_event_t *button);
static void dispatch_boot_button(button_action_t action);
static void dispatch_key_button(button_action_t action);
static void dispatch_ai_active_boot_button(button_action_t action);
static void submit_sr_turn_audio(const char *source);
static void log_ai_service_event(ai_service_event_t ai_event);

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

static void on_button_event(const button_service_event_t *button, void *ctx)
{
    (void)ctx;

    if (button == NULL) {
        return;
    }

    app_event_t event = {
        .type = APP_EVENT_BUTTON,
        .timestamp_ms = esp_timer_get_time() / 1000,
        .payload.button = *button,
    };

    esp_err_t ret = app_event_bus_post(&event);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "post button event failed: %s", esp_err_to_name(ret));
    }
}

static void on_sensor_updated(void *ctx)
{
    (void)ctx;
    post_app_event(APP_EVENT_SENSOR_UPDATED);
}

static void on_time_updated(void *ctx)
{
    (void)ctx;
    post_app_event(APP_EVENT_TIME_UPDATED);
}

static void on_network_updated(void *ctx)
{
    (void)ctx;
    post_app_event(APP_EVENT_NETWORK_UPDATED);
}

static void on_ai_service_event(ai_service_event_t ai_event, void *ctx)
{
    (void)ctx;

    log_ai_service_event(ai_event);

    switch (ai_event) {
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
        (void)sr_service_set_ai_state(AI_SERVICE_STATE_LISTENING);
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

static void on_sr_service_event(sr_service_event_t sr_event, void *ctx)
{
    (void)ctx;

    switch (sr_event) {
    case SR_SERVICE_EVENT_WAKE_WORD:
        post_app_event(APP_EVENT_AI_WAKE_WORD);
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

esp_err_t app_application_start(void)
{
    return app_core_start();
}

esp_err_t app_core_start(void)
{
    ESP_RETURN_ON_ERROR(app_event_bus_init(), TAG, "event bus init failed");
    ESP_RETURN_ON_ERROR(display_service_init(), TAG, "display service init failed");
    ESP_RETURN_ON_ERROR(app_ui_init(), TAG, "ui init failed");

    esp_err_t i2c_ret = i2c_bus_init();
    if (i2c_ret != ESP_OK) {
        ESP_LOGW(TAG, "I2C init failed, continue without I2C devices: %s",
                 esp_err_to_name(i2c_ret));
    }

    esp_err_t sensor_ret = sensor_service_init(on_sensor_updated, NULL);
    if (sensor_ret != ESP_OK) {
        ESP_LOGW(TAG, "sensor service init failed: %s", esp_err_to_name(sensor_ret));
    }

    esp_err_t time_ret = time_service_init(on_time_updated, NULL);
    if (time_ret != ESP_OK) {
        ESP_LOGW(TAG, "time service init failed: %s", esp_err_to_name(time_ret));
    }

    ESP_RETURN_ON_ERROR(app_page_manager_init(), TAG, "page manager init failed");
    ESP_RETURN_ON_ERROR(app_chat_overlay_controller_init(), TAG, "chat overlay init failed");
    ESP_RETURN_ON_ERROR(audio_service_init(), TAG, "audio service init failed");
    ESP_RETURN_ON_ERROR(network_service_init(on_network_updated, NULL), TAG, "network service init failed");
    {
        ai_service_config_t ai_config;
        ai_service_config_init_defaults(&ai_config);
        ai_config.event_cb = on_ai_service_event;
        ESP_RETURN_ON_ERROR(ai_service_init(&ai_config), TAG, "AI service init failed");
        ESP_RETURN_ON_ERROR(ai_service_start(), TAG, "AI service start failed");
    }
    {
        sr_service_config_t sr_config;
        sr_service_config_init_defaults(&sr_config);
        /*
         * P0 先接通 SRService/AppEvent/AIService 管线；ESP-SR backend 接入前，
         * 默认不抢占麦克风，避免破坏 BOOT 固定录音兜底路径。
         */
        sr_config.enable_wake_word = false;
        sr_config.enable_vad = false;
        esp_err_t sr_ret = sr_service_start(&sr_config, on_sr_service_event, NULL);
        if (sr_ret != ESP_OK) {
            ESP_LOGW(TAG, "SR service start failed: %s", esp_err_to_name(sr_ret));
        }
    }
    ESP_RETURN_ON_ERROR(button_service_init(on_button_event, NULL), TAG, "button service init failed");

    {
        sensor_snapshot_t sensor_snap;
        sensor_service_get_snapshot(&sensor_snap);
        app_ui_set_sensor_snapshot(&sensor_snap);

        time_snapshot_t time_snap;
        time_service_get_snapshot(&time_snap);
        app_ui_set_time_snapshot(&time_snap);
    }

    app_ui_show_page(APP_PAGE_HOME);

    if (sensor_ret == ESP_OK) {
        sensor_service_start();
    }

    if (time_ret == ESP_OK) {
        time_service_start();
    }

    esp_err_t net_err = network_service_start_async();
    if (net_err != ESP_OK) {
        ESP_LOGW(TAG, "network async start failed: %s", esp_err_to_name(net_err));
    }

    while (true) {
        app_event_t event;

        if (!app_event_bus_receive(&event, 1000)) {
            continue;
        }

        dispatch_event(&event);
    }

    return ESP_OK;
}

static void refresh_data_bound_page(void)
{
    app_page_t page = app_page_manager_get_current_page();

    if (page == APP_PAGE_HOME || page == APP_PAGE_INFO) {
        app_page_manager_refresh();
    }
}

static void dispatch_event(const app_event_t *event)
{
    if (event == NULL) {
        return;
    }

    ESP_LOGD(TAG, "dispatch event: %s", app_event_type_to_str(event->type));

    switch (event->type) {
    case APP_EVENT_BUTTON:
        dispatch_button_event(&event->payload.button);
        break;

    case APP_EVENT_NAV_NEXT_PAGE:
        app_chat_overlay_controller_close();
        app_page_manager_next_page();
        break;

    case APP_EVENT_NAV_HOME:
        app_chat_overlay_controller_close();
        app_page_manager_go_home();
        break;

    case APP_EVENT_AI_ACTIVATE:
        if (ai_service_activate() != ESP_OK) {
            app_chat_overlay_controller_show_error("AI Busy");
        }
        break;

    case APP_EVENT_AI_LISTENING:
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

    case APP_EVENT_AI_WAKE_WORD:
        app_chat_overlay_controller_activate();
        if (ai_service_activate() != ESP_OK) {
            app_chat_overlay_controller_show_error("AI Busy");
        }
        break;

    case APP_EVENT_AI_SPEECH_START:
        app_chat_overlay_controller_activate();
        break;

    case APP_EVENT_AI_SPEECH_END:
        submit_sr_turn_audio("speech_end");
        break;

    case APP_EVENT_AI_INTERRUPT:
        (void)ai_service_cancel();
        submit_sr_turn_audio("interrupt");
        break;

    case APP_EVENT_AI_SR_TIMEOUT:
        submit_sr_turn_audio("timeout");
        break;

    case APP_EVENT_AI_SR_ERROR:
        app_chat_overlay_controller_show_error("SR Error");
        break;

    case APP_EVENT_SENSOR_UPDATED: {
        sensor_snapshot_t snap;
        sensor_service_get_snapshot(&snap);
        app_ui_set_sensor_snapshot(&snap);
        refresh_data_bound_page();
        break;
    }

    case APP_EVENT_TIME_UPDATED: {
        time_snapshot_t snap;
        time_service_get_snapshot(&snap);
        app_ui_set_time_snapshot(&snap);

        app_ui_refresh_status_bar(app_page_manager_get_current_page());
        refresh_data_bound_page();

        break;
    }

    case APP_EVENT_NETWORK_UPDATED: {
        const network_snapshot_t *snap = network_service_get_snapshot();
        if (snap != NULL) {
            app_ui_set_network_snapshot(snap);

            if (snap->status == NETWORK_STATUS_CONNECTED &&
                snap->wifi_connected &&
                snap->has_ip) {
                time_service_on_network_connected();
                /* 网络已拿到 IP 时同步刷新一次时间快照，避免 Home 等到下一次分钟 tick。 */
                time_service_refresh_snapshot();
                time_snapshot_t time_snap;
                time_service_get_snapshot(&time_snap);
                app_ui_set_time_snapshot(&time_snap);
            } else if (!snap->wifi_connected || !snap->has_ip) {
                time_service_on_network_disconnected();
            }
        }

        app_ui_refresh_status_bar(app_page_manager_get_current_page());
        refresh_data_bound_page();

        break;
    }

    default:
        ESP_LOGW(TAG, "unhandled event: %s", app_event_type_to_str(event->type));
        break;
    }
}

static void submit_sr_turn_audio(const char *source)
{
    uint8_t *pcm = NULL;
    size_t pcm_len = 0;
    uint32_t duration_ms = 0;
    esp_err_t ret;

    ret = sr_service_take_turn_audio(&pcm, &pcm_len, &duration_ms);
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

static void dispatch_button_event(const button_service_event_t *button)
{
    if (button == NULL) {
        return;
    }

    if (button->id == BUTTON_ID_BOOT &&
        ai_service_is_active()) {
        dispatch_ai_active_boot_button(button->action);
        return;
    }

    switch (button->id) {
    case BUTTON_ID_BOOT:
        dispatch_boot_button(button->action);
        break;

    case BUTTON_ID_KEY:
        dispatch_key_button(button->action);
        break;

    default:
        ESP_LOGW(TAG, "unknown button id: %d", button->id);
        break;
    }
}

static void dispatch_key_button(button_action_t action)
{
    if (action == BUTTON_ACTION_VERY_LONG_PRESS &&
        app_page_manager_get_current_page() == APP_PAGE_INFO) {
        ESP_LOGI(TAG, "Info KEY very long press: reset Wi-Fi and start provisioning");

        esp_err_t ret = network_service_reset_credentials();
        if (ret != ESP_OK) {
            ESP_LOGW(TAG, "reset Wi-Fi credentials failed: %s", esp_err_to_name(ret));
        }

        ret = network_service_start_provisioning();
        if (ret != ESP_OK) {
            ESP_LOGW(TAG, "start provisioning failed: %s", esp_err_to_name(ret));
        }

        return;
    }

    if (action == BUTTON_ACTION_VERY_LONG_PRESS) {
        ESP_LOGD(TAG, "ignore very long key action on page: %s",
                 app_page_to_str(app_page_manager_get_current_page()));
        return;
    }

    app_page_manager_handle_key_button(action);
}

static void dispatch_ai_active_boot_button(button_action_t action)
{
    switch (action) {
    case BUTTON_ACTION_SINGLE_CLICK: {
        ai_service_snapshot_t snap;
        ai_service_get_snapshot(&snap);
        if (snap.state == AI_SERVICE_STATE_LISTENING) {
            ESP_LOGI(TAG, "AI BOOT single click: record fixed %ums turn",
                     (unsigned)APP_CORE_AI_RECORD_DURATION_MS);
            (void)ai_service_record_and_submit_turn(APP_CORE_AI_RECORD_DURATION_MS);
        } else {
            ESP_LOGI(TAG, "AI BOOT single click: cancel current turn");
            (void)ai_service_cancel();
        }
        break;
    }

    case BUTTON_ACTION_DOUBLE_CLICK:
        ESP_LOGI(TAG, "AI BOOT double click: end session");
        (void)ai_service_end();
        app_page_manager_go_home();
        break;

    case BUTTON_ACTION_LONG_PRESS:
        ESP_LOGI(TAG, "AI BOOT long press: activate session");
        (void)ai_service_activate();
        break;

    default:
        ESP_LOGW(TAG, "unhandled AI active BOOT action: %d", action);
        break;
    }
}

static void dispatch_boot_button(button_action_t action)
{
    app_event_t event = {
        .timestamp_ms = esp_timer_get_time() / 1000,
    };

    switch (action) {
    case BUTTON_ACTION_SINGLE_CLICK:
        event.type = APP_EVENT_NAV_NEXT_PAGE;
        break;

    case BUTTON_ACTION_DOUBLE_CLICK:
        event.type = APP_EVENT_NAV_HOME;
        break;

    case BUTTON_ACTION_LONG_PRESS:
        event.type = APP_EVENT_AI_ACTIVATE;
        break;

    default:
        ESP_LOGW(TAG, "unhandled BOOT action: %d", action);
        return;
    }

    dispatch_event(&event);
}
