#include "app_page_manager.h"

#include "app_footer_bar.h"
#include "app_types.h"
#include "app_ui.h"
#include "esp_log.h"

static const char *TAG = "page_manager";

static app_page_t s_current_page = APP_PAGE_HOME;
static app_page_t s_previous_page = APP_PAGE_HOME;

static void switch_to_page(app_page_t page)
{
    if (s_current_page == page) {
        app_ui_show_page(page);
        app_footer_bar_set_page(page);
        return;
    }

    ESP_LOGI(TAG, "page %s -> %s",
             app_page_to_str(s_current_page),
             app_page_to_str(page));
    s_current_page = page;
    app_ui_show_page(page);
    app_footer_bar_set_page(page);
}

static void switch_to_next_page(void)
{
    if (s_current_page == APP_PAGE_CHAT) {
        switch_to_page(s_previous_page);
        return;
    }

    switch (s_current_page) {
    case APP_PAGE_HOME:
        switch_to_page(APP_PAGE_GAME);
        break;
    case APP_PAGE_GAME:
        switch_to_page(APP_PAGE_INFO);
        break;
    case APP_PAGE_INFO:
    default:
        switch_to_page(APP_PAGE_HOME);
        break;
    }
}

static void handle_key_short(void)
{
    switch (s_current_page) {
    case APP_PAGE_GAME:
        app_ui_game_add_merit();
        break;
    case APP_PAGE_HOME:
    case APP_PAGE_INFO:
    case APP_PAGE_CHAT:
    default:
        ESP_LOGI(TAG, "KEY_SHORT page action reserved");
        break;
    }
}

static void handle_boot_back(void)
{
    switch_to_next_page();
}

static void handle_boot_chat(void)
{
    ESP_LOGI(TAG, "BOOT_CHAT reserved for chat overlay");
}

esp_err_t app_page_manager_init(void)
{
    s_current_page = APP_PAGE_HOME;
    s_previous_page = APP_PAGE_HOME;
    app_footer_bar_set_page(APP_PAGE_HOME);
    ESP_LOGI(TAG, "page manager init ok");
    return ESP_OK;
}

void app_page_manager_handle_event(const app_event_t *event)
{
    if (event == NULL) {
        return;
    }

    ESP_LOGI(TAG, "handle event: %s", app_event_type_to_str(event->type));
    switch (event->type) {
    case APP_EVENT_KEY_SHORT:
        handle_key_short();
        break;
    case APP_EVENT_KEY_LONG:
        if (s_current_page == APP_PAGE_GAME) {
            app_ui_game_add_merit();
        } else {
            ESP_LOGI(TAG, "KEY_LONG reserved for page action");
        }
        break;
    case APP_EVENT_BOOT_BACK:
        handle_boot_back();
        break;
    case APP_EVENT_BOOT_CHAT:
        handle_boot_chat();
        break;
    case APP_EVENT_BOOT_HOME:
        switch_to_page(APP_PAGE_HOME);
        break;
    default:
        break;
    }
}
