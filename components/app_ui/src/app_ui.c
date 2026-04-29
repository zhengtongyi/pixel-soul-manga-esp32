#include "app_ui.h"

#include "app_config.h"
#include "app_display_service.h"
#include "app_footer_bar.h"
#include "app_ui_internal.h"
#include "esp_log.h"

#include <stdbool.h>

#define UI_STATUS_H  32
#define UI_CONTENT_X 6
#define UI_CONTENT_Y 34
#define UI_CONTENT_W 388
#define UI_CONTENT_H 212

typedef struct {
    lv_obj_t *screen;
    lv_obj_t *status_bar;
    lv_obj_t *status_time_label;
    lv_obj_t *status_page_label;
    lv_obj_t *status_wifi_label;
    lv_obj_t *status_battery_label;
    lv_obj_t *content;
    app_page_t current_page;
    bool ready;
} app_ui_ctx_t;

static const char *TAG = "ui";
static app_ui_ctx_t s_ui;
static app_network_snapshot_t s_net_snapshot;
static app_sensor_snapshot_t s_sensor_snapshot;
static app_time_snapshot_t s_time_snapshot;

static void ui_update_status(app_page_t page)
{
    const char *time_text = s_time_snapshot.valid ? s_time_snapshot.time_text : "--:--";

    lv_label_set_text(s_ui.status_time_label, time_text);
    lv_label_set_text(s_ui.status_page_label, app_page_to_str(page));
    lv_label_set_text(s_ui.status_battery_label, LV_SYMBOL_BATTERY_FULL);

    bool show_wifi = (s_net_snapshot.status == APP_NETWORK_STATUS_CONNECTED &&
                      s_net_snapshot.has_ip);
    lv_label_set_text(s_ui.status_wifi_label, show_wifi ? LV_SYMBOL_WIFI : "");
}

static void render_page_content(app_page_t page)
{
    switch (page) {
    case APP_PAGE_HOME:
        app_ui_page_home_render(s_ui.content);
        break;
    case APP_PAGE_GAME:
        app_ui_page_game_render(s_ui.content);
        break;
    case APP_PAGE_INFO:
        app_ui_page_info_render(s_ui.content);
        break;
    default:
        app_ui_create_center_label(s_ui.content, "UNKNOWN");
        break;
    }
}

esp_err_t app_ui_init(void)
{
    if (s_ui.ready) {
        return ESP_OK;
    }

    if (!app_display_lock(APP_DISPLAY_LOCK_TIMEOUT_MS)) {
        ESP_LOGE(TAG, "ui init skipped: LVGL lock timeout");
        return ESP_ERR_TIMEOUT;
    }

    s_ui.screen = lv_screen_active();
    lv_obj_set_style_bg_color(s_ui.screen, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(s_ui.screen, LV_OPA_COVER, 0);

    s_ui.status_bar = app_ui_create_plain_obj(s_ui.screen);
    lv_obj_set_pos(s_ui.status_bar, 0, 0);
    lv_obj_set_size(s_ui.status_bar, APP_SCREEN_WIDTH, UI_STATUS_H);
    lv_obj_set_style_bg_color(s_ui.status_bar, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_ui.status_bar, LV_OPA_COVER, 0);

    s_ui.status_time_label = lv_label_create(s_ui.status_bar);
    lv_obj_set_pos(s_ui.status_time_label, 8, 2);
    lv_obj_set_style_text_color(s_ui.status_time_label, lv_color_white(), 0);
    app_ui_apply_font(s_ui.status_time_label, &pixel_soul_cn_24);

    s_ui.status_page_label = lv_label_create(s_ui.status_bar);
    lv_obj_set_pos(s_ui.status_page_label, 140, 2);
    lv_obj_set_size(s_ui.status_page_label, 120, 28);
    lv_obj_set_style_text_align(s_ui.status_page_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(s_ui.status_page_label, lv_color_white(), 0);
    app_ui_apply_font(s_ui.status_page_label, &pixel_soul_cn_24);

    s_ui.status_wifi_label = lv_label_create(s_ui.status_bar);
    lv_obj_set_pos(s_ui.status_wifi_label, 316, 1);
    lv_obj_set_size(s_ui.status_wifi_label, 32, UI_STATUS_H);
    lv_obj_set_style_text_align(s_ui.status_wifi_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(s_ui.status_wifi_label, lv_color_white(), 0);
    app_ui_apply_font(s_ui.status_wifi_label, &lv_font_montserrat_26);

    s_ui.status_battery_label = lv_label_create(s_ui.status_bar);
    lv_obj_set_pos(s_ui.status_battery_label, 356, 1);
    lv_obj_set_size(s_ui.status_battery_label, 36, UI_STATUS_H);
    lv_obj_set_style_text_align(s_ui.status_battery_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(s_ui.status_battery_label, lv_color_white(), 0);
    app_ui_apply_font(s_ui.status_battery_label, &lv_font_montserrat_26);

    s_ui.content = app_ui_create_frame(s_ui.screen, UI_CONTENT_X, UI_CONTENT_Y, UI_CONTENT_W, UI_CONTENT_H);

    esp_err_t footer_ret = app_footer_bar_create(s_ui.screen);
    if (footer_ret != ESP_OK) {
        app_display_unlock();
        return footer_ret;
    }

    s_ui.current_page = APP_PAGE_HOME;
    s_ui.ready = true;

    app_display_unlock();

    ESP_LOGI(TAG, "ui init ok");
    return ESP_OK;
}

void app_ui_show_page(app_page_t page)
{
    if (!s_ui.ready) {
        ESP_LOGE(TAG, "show page skipped: ui not ready");
        return;
    }

    if (!app_display_lock(APP_DISPLAY_LOCK_TIMEOUT_MS)) {
        ESP_LOGE(TAG, "show page skipped: LVGL lock timeout");
        return;
    }

    s_ui.current_page = page;

    ui_update_status(page);
    lv_obj_set_style_border_width(s_ui.content, (page == APP_PAGE_HOME || page == APP_PAGE_GAME) ? 0 : 2, 0);

    app_ui_page_game_reset_refs();
    lv_obj_clean(s_ui.content);
    render_page_content(page);

    app_display_unlock();

    ESP_LOGI(TAG, "show page: %s", app_page_to_str(page));
}

void app_ui_refresh_status_bar(app_page_t page)
{
    if (!s_ui.ready) {
        return;
    }

    if (!app_display_lock(APP_DISPLAY_LOCK_TIMEOUT_MS)) {
        return;
    }

    ui_update_status(page);
    app_display_unlock();
}

void app_ui_game_add_merit(void)
{
    if (!s_ui.ready || s_ui.current_page != APP_PAGE_GAME) {
        return;
    }

    app_ui_page_game_add_merit();
}

void app_ui_set_network_snapshot(const app_network_snapshot_t *snapshot)
{
    if (snapshot != NULL) {
        s_net_snapshot = *snapshot;
    }
}

const app_network_snapshot_t *app_ui_get_network_snapshot(void)
{
    return &s_net_snapshot;
}

void app_ui_set_sensor_snapshot(const app_sensor_snapshot_t *snapshot)
{
    if (snapshot != NULL) {
        s_sensor_snapshot = *snapshot;
    }
}

void app_ui_set_time_snapshot(const app_time_snapshot_t *snapshot)
{
    if (snapshot != NULL) {
        s_time_snapshot = *snapshot;
    }
}

const app_sensor_snapshot_t *app_ui_get_sensor_snapshot(void)
{
    return &s_sensor_snapshot;
}

const app_time_snapshot_t *app_ui_get_time_snapshot(void)
{
    return &s_time_snapshot;
}
