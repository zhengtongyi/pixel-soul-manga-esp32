#include "app_core.h"

#include "app_button_service.h"
#include "app_chat_overlay_controller.h"
#include "app_display_service.h"
#include "app_event_bus.h"
#include "app_page_manager.h"
#include "app_types.h"
#include "app_ui.h"
#include "esp_check.h"
#include "esp_log.h"

static const char *TAG = "app_core";

esp_err_t app_core_start(void)
{
    ESP_RETURN_ON_ERROR(app_event_bus_init(), TAG, "event bus init failed");
    ESP_RETURN_ON_ERROR(app_display_service_init(), TAG, "display service init failed");
    ESP_RETURN_ON_ERROR(app_ui_init(), TAG, "ui init failed");
    ESP_RETURN_ON_ERROR(app_page_manager_init(), TAG, "page manager init failed");
    ESP_RETURN_ON_ERROR(app_chat_overlay_controller_init(), TAG, "chat overlay init failed");
    ESP_RETURN_ON_ERROR(app_button_service_init(), TAG, "button service init failed");

    app_ui_show_page(APP_PAGE_HOME);

    while (true) {
        app_event_t event;
        if (app_event_bus_receive(&event, 1000)) {
            if (app_chat_overlay_controller_handle_event(&event)) {
                continue;
            }
            app_page_manager_handle_event(&event);
        }
    }

    return ESP_OK;
}
