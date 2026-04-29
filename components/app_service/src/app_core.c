#include "app_core.h"

#include "app_button_service.h"
#include "app_chat_overlay_controller.h"
#include "app_display_service.h"
#include "app_event_bus.h"
#include "app_network_service.h"
#include "app_page_manager.h"
#include "app_types.h"
#include "app_ui.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_timer.h"

static const char *TAG = "app_core";

static void dispatch_event(const app_event_t *event);
static void dispatch_button_event(const app_button_event_t *button);
static void dispatch_boot_button(app_button_action_t action);
static void dispatch_key_button(app_button_action_t action);
static void dispatch_ai_active_boot_button(app_button_action_t action);

esp_err_t app_core_start(void)
{
    ESP_RETURN_ON_ERROR(app_event_bus_init(), TAG, "event bus init failed");
    ESP_RETURN_ON_ERROR(app_display_service_init(), TAG, "display service init failed");
    ESP_RETURN_ON_ERROR(app_ui_init(), TAG, "ui init failed");
    ESP_RETURN_ON_ERROR(app_page_manager_init(), TAG, "page manager init failed");
    ESP_RETURN_ON_ERROR(app_chat_overlay_controller_init(), TAG, "chat overlay init failed");
    ESP_RETURN_ON_ERROR(app_network_service_init(), TAG, "network service init failed");
    ESP_RETURN_ON_ERROR(app_button_service_init(), TAG, "button service init failed");

    app_ui_show_page(APP_PAGE_HOME);

    /* start network async — must not block the event loop */
    esp_err_t net_err = app_network_service_start_async();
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
        if (!app_network_service_is_connected()) {
            const app_network_snapshot_t *net = app_network_service_get_snapshot();

            if (net->status == APP_NETWORK_STATUS_CONNECTING) {
                app_chat_overlay_controller_show_error("Network Connecting");
            } else if (net->status == APP_NETWORK_STATUS_PROVISIONING ||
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

    case APP_EVENT_NETWORK_UPDATED: {
        const app_network_snapshot_t *snap = app_network_service_get_snapshot();
        if (snap != NULL) {
            app_ui_set_network_snapshot(snap);
        }
        app_page_manager_refresh();
        break;
    }

    default:
        ESP_LOGW(TAG, "unhandled event: %s", app_event_type_to_str(event->type));
        break;
    }
}

static void dispatch_button_event(const app_button_event_t *button)
{
    if (button == NULL) {
        return;
    }

    if (button->id == APP_BUTTON_ID_BOOT &&
        app_chat_overlay_controller_is_active()) {
        dispatch_ai_active_boot_button(button->action);
        return;
    }

    switch (button->id) {
    case APP_BUTTON_ID_BOOT:
        dispatch_boot_button(button->action);
        break;

    case APP_BUTTON_ID_KEY:
        dispatch_key_button(button->action);
        break;

    default:
        ESP_LOGW(TAG, "unknown button id: %d", button->id);
        break;
    }
}

static void dispatch_key_button(app_button_action_t action)
{
    if (action == APP_BUTTON_ACTION_VERY_LONG_PRESS &&
        app_page_manager_get_current_page() == APP_PAGE_INFO) {
        ESP_LOGI(TAG, "Info KEY very long press: reset Wi-Fi and start provisioning");

        esp_err_t ret = app_network_service_reset_credentials();
        if (ret != ESP_OK) {
            ESP_LOGW(TAG, "reset Wi-Fi credentials failed: %s", esp_err_to_name(ret));
        }

        ret = app_network_service_start_provisioning();
        if (ret != ESP_OK) {
            ESP_LOGW(TAG, "start provisioning failed: %s", esp_err_to_name(ret));
        }

        return;
    }

    if (action == APP_BUTTON_ACTION_VERY_LONG_PRESS) {
        ESP_LOGD(TAG, "ignore very long key action on page: %s",
                 app_page_to_str(app_page_manager_get_current_page()));
        return;
    }

    app_page_manager_handle_key_button(action);
}

static void dispatch_ai_active_boot_button(app_button_action_t action)
{
    switch (action) {
    case APP_BUTTON_ACTION_SINGLE_CLICK:
        app_chat_overlay_controller_close();
        break;

    case APP_BUTTON_ACTION_DOUBLE_CLICK:
        app_chat_overlay_controller_close();
        app_page_manager_go_home();
        break;

    case APP_BUTTON_ACTION_LONG_PRESS:
        app_chat_overlay_controller_activate();
        break;

    default:
        ESP_LOGW(TAG, "unhandled AI active BOOT action: %d", action);
        break;
    }
}

static void dispatch_boot_button(app_button_action_t action)
{
    app_event_t event = {
        .timestamp_ms = esp_timer_get_time() / 1000,
    };

    switch (action) {
    case APP_BUTTON_ACTION_SINGLE_CLICK:
        event.type = APP_EVENT_NAV_NEXT_PAGE;
        break;

    case APP_BUTTON_ACTION_DOUBLE_CLICK:
        event.type = APP_EVENT_NAV_HOME;
        break;

    case APP_BUTTON_ACTION_LONG_PRESS:
        event.type = APP_EVENT_AI_ACTIVATE;
        break;

    default:
        ESP_LOGW(TAG, "unhandled BOOT action: %d", action);
        return;
    }

    dispatch_event(&event);
}
