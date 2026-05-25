#include "app_page_manager.h"

#include "app_footer_bar.h"
#include "app_types.h"
#include "app_ui.h"
#include "esp_log.h"

static const char *TAG = "page_manager";

static app_page_t s_current_page = APP_PAGE_HOME;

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

esp_err_t app_page_manager_init(void)
{
    s_current_page = APP_PAGE_HOME;
    app_footer_bar_set_page(APP_PAGE_HOME);
    ESP_LOGI(TAG, "page manager init ok");
    return ESP_OK;
}

void app_page_manager_next_page(void)
{
    switch_to_next_page();
}

void app_page_manager_go_home(void)
{
    switch_to_page(APP_PAGE_HOME);
}

void app_page_manager_refresh(void)
{
    app_ui_show_page(s_current_page);
}

void app_page_manager_refresh_data_bound_page(void)
{
    if (s_current_page == APP_PAGE_HOME || s_current_page == APP_PAGE_INFO) {
        app_page_manager_refresh();
    }
}

app_page_t app_page_manager_get_current_page(void)
{
    return s_current_page;
}
