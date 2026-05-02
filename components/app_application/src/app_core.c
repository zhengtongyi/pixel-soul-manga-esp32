#include "app_core.h"

#include "app_application.h"
#include "app_chat_overlay_event.h"
#include "display_service.h"
#include "app_event_bus.h"
#include "app_page_manager.h"
#include "app_types.h"
#include "app_ui.h"
#include "button_service.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "i2c_bus.h"
#include "network_service.h"
#include "sensor_service.h"
#include "time_service.h"

static const char *TAG = "app_core";

static void refresh_data_bound_page(void);
static void dispatch_event(const app_event_t *event);
static void dispatch_button_event(const button_event_t *button);
static void dispatch_boot_button(button_action_t action);
static void dispatch_key_button(button_action_t action);
static void dispatch_ai_active_boot_button(button_action_t action);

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

static void on_button_event(const button_event_t *button, void *ctx)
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
    ESP_RETURN_ON_ERROR(network_service_init(on_network_updated, NULL), TAG, "network service init failed");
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

    case APP_EVENT_AI_ACTIVATE: {
        if (!network_service_is_connected()) {
            const network_snapshot_t *net = network_service_get_snapshot();

            if (net->status == NETWORK_STATUS_CONNECTING) {
                app_chat_overlay_controller_show_error("Network Connecting");
            } else if (net->status == NETWORK_STATUS_PROVISIONING ||
                       net->provisioning_active) {
                app_chat_overlay_controller_show_error("Setup Wi-Fi First");
            } else {
                app_chat_overlay_controller_show_error("Network Offline");
            }
            break;
        }
        app_chat_overlay_controller_activate();
        break;
    }

    case APP_EVENT_AI_REPLY_TEXT:
        app_chat_overlay_controller_set_reply_text((const char *)event->data);
        break;

    case APP_EVENT_AI_DONE:
        app_chat_overlay_controller_done();
        break;

    case APP_EVENT_AI_ERROR:
        app_chat_overlay_controller_error();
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

static void dispatch_button_event(const button_event_t *button)
{
    if (button == NULL) {
        return;
    }

    if (button->id == BUTTON_ID_BOOT &&
        app_chat_overlay_controller_is_active()) {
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
    case BUTTON_ACTION_SINGLE_CLICK:
        app_chat_overlay_controller_close();
        break;

    case BUTTON_ACTION_DOUBLE_CLICK:
        app_chat_overlay_controller_close();
        app_page_manager_go_home();
        break;

    case BUTTON_ACTION_LONG_PRESS:
        app_chat_overlay_controller_activate();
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
