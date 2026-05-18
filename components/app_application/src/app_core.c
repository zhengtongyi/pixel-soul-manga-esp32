#include "app_core.h"

#include "app_application.h"
#include "app_event_bus.h"
#include "app_ai_flow.h"
#include "app_chat_overlay_event.h"
#include "app_data_flow.h"
#include "app_game_flow.h"
#include "app_input_policy.h"
#include "app_nav_flow.h"
#include "app_page_manager.h"
#include "app_ui.h"
#include "display_service.h"
#include "ai_service.h"
#include "audio_service.h"
#include "button_service.h"
#include "bsp_i2c.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "network_service.h"
#include "sensor_service.h"
#include "sr_service.h"
#include "time_service.h"

static const char *TAG = "app_core";

static void dispatch_event(const app_event_t *event);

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
    app_ai_flow_on_ai_service_event(ai_event);
}

static void on_sr_service_event(sr_service_event_t sr_event, void *ctx)
{
    (void)ctx;
    app_ai_flow_on_sr_service_event(sr_event);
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

    esp_err_t i2c_ret = bsp_i2c_bus_init();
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
         * 第二阶段默认启用真实 SR 主链路：SRService 长期持有麦克风，
         * 通过 WakeNet/VAD 事件驱动 AppCore 提交完整 turn。
         */
        esp_err_t sr_ret = sr_service_start(&sr_config, on_sr_service_event, NULL);
        if (sr_ret != ESP_OK) {
            ESP_LOGW(TAG, "SR service start failed: %s", esp_err_to_name(sr_ret));
        }
    }
    ESP_RETURN_ON_ERROR(button_service_init(on_button_event, NULL), TAG, "button service init failed");

    app_data_flow_load_initial_snapshots();
    app_game_flow_init();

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

static void dispatch_event(const app_event_t *event)
{
    if (event == NULL) {
        return;
    }

    ESP_LOGD(TAG, "dispatch event: %s", app_event_type_to_str(event->type));

    switch (event->type) {
    case APP_EVENT_BUTTON:
        app_input_policy_handle_button(&event->payload.button);
        break;

    case APP_EVENT_NAV_NEXT_PAGE:
        app_nav_flow_next_page();
        break;

    case APP_EVENT_NAV_HOME:
        app_nav_flow_go_home();
        break;

    case APP_EVENT_AI_ACTIVATE:
    case APP_EVENT_AI_IDLE:
    case APP_EVENT_AI_LISTENING:
    case APP_EVENT_AI_THINKING:
    case APP_EVENT_AI_SPEAKING:
    case APP_EVENT_AI_REPLY_TEXT:
    case APP_EVENT_AI_DONE:
    case APP_EVENT_AI_ERROR:
    case APP_EVENT_AI_WAKE_WORD:
    case APP_EVENT_AI_SPEECH_START:
    case APP_EVENT_AI_SPEECH_END:
    case APP_EVENT_AI_INTERRUPT:
    case APP_EVENT_AI_SR_TIMEOUT:
    case APP_EVENT_AI_SR_ERROR:
        app_ai_flow_handle_event(event->type);
        break;

    case APP_EVENT_SENSOR_UPDATED:
    case APP_EVENT_TIME_UPDATED:
    case APP_EVENT_NETWORK_UPDATED:
        app_data_flow_handle_event(event->type);
        break;

    default:
        ESP_LOGW(TAG, "unhandled event: %s", app_event_type_to_str(event->type));
        break;
    }
}
