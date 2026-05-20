#include "app_ui.h"

#include "display_config.h"
#include "display_service.h"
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
static app_status_model_t s_status_model = {
    .time_text = "--:--",
};
static app_home_model_t s_home_model = {
    .date_text = "DATE N/A",
    .hour_text = "--",
    .minute_text = "--",
    .temp_text = "--.-C",
    .humidity_text = "--%",
    .pet_slot = APP_HOME_PET_SLOT_STUDY_AM,
};
static app_info_model_t s_info_model = {
    .wifi_text = "Disconnected",
    .ip_text = "--.--.--.--",
    .ai_text = "N/A",
    .sr_text = "N/A",
    .time_text = "N/A",
    .mic_text = "N/A",
    .sensor_text = "N/A",
};
static app_game_model_t s_game_model;
static app_footer_model_t s_footer_model = {
    .mode = APP_FOOTER_MODE_PAGE_HINTS,
};

static void ui_update_status(app_page_t page)
{
    const char *time_text = s_status_model.time_text[0] ? s_status_model.time_text : "--:--";

    lv_label_set_text(s_ui.status_time_label, time_text);
    lv_label_set_text(s_ui.status_page_label, app_page_to_str(page));
    lv_label_set_text(s_ui.status_battery_label, LV_SYMBOL_BATTERY_FULL);

    lv_label_set_text(s_ui.status_wifi_label, s_status_model.wifi_connected ? LV_SYMBOL_WIFI : "");
}

static void render_page_content(app_page_t page)
{
    switch (page) {
    case APP_PAGE_HOME:
        app_ui_page_home_render(s_ui.content, &s_home_model);
        break;
    case APP_PAGE_GAME:
        app_ui_page_game_render(s_ui.content, &s_game_model);
        break;
    case APP_PAGE_INFO:
        app_ui_page_info_render(s_ui.content, &s_info_model);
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

    if (!display_lock(DISPLAY_LOCK_TIMEOUT_MS)) {
        ESP_LOGE(TAG, "ui init skipped: LVGL lock timeout");
        return ESP_ERR_TIMEOUT;
    }

    s_ui.screen = lv_screen_active();
    lv_obj_set_style_bg_color(s_ui.screen, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(s_ui.screen, LV_OPA_COVER, 0);

    s_ui.status_bar = app_ui_create_plain_obj(s_ui.screen);
    lv_obj_set_pos(s_ui.status_bar, 0, 0);
    lv_obj_set_size(s_ui.status_bar, DISPLAY_SCREEN_WIDTH, UI_STATUS_H);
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
        display_unlock();
        return footer_ret;
    }

    s_ui.current_page = APP_PAGE_HOME;
    s_ui.ready = true;

    display_unlock();

    ESP_LOGI(TAG, "ui init ok");
    return ESP_OK;
}

void app_ui_show_page(app_page_t page)
{
    if (!s_ui.ready) {
        ESP_LOGE(TAG, "show page skipped: ui not ready");
        return;
    }

    if (!display_lock(DISPLAY_LOCK_TIMEOUT_MS)) {
        ESP_LOGE(TAG, "show page skipped: LVGL lock timeout");
        return;
    }

    s_ui.current_page = page;

    ui_update_status(page);
    lv_obj_set_style_border_width(s_ui.content, (page == APP_PAGE_HOME || page == APP_PAGE_GAME) ? 0 : 2, 0);

    app_ui_page_home_reset_refs();
    app_ui_page_game_reset_refs();
    lv_obj_clean(s_ui.content);
    render_page_content(page);

    display_unlock();

    ESP_LOGI(TAG, "show page: %s", app_page_to_str(page));
}

void app_ui_refresh_status_bar(app_page_t page)
{
    if (!s_ui.ready) {
        return;
    }

    if (!display_lock(DISPLAY_LOCK_TIMEOUT_MS)) {
        return;
    }

    ui_update_status(page);
    display_unlock();
}

void app_ui_set_status_model(const app_status_model_t *model)
{
    if (model != NULL) {
        s_status_model = *model;
    }
}

void app_ui_set_home_model(const app_home_model_t *model)
{
    if (model != NULL) {
        s_home_model = *model;
    }
}

void app_ui_set_info_model(const app_info_model_t *model)
{
    if (model != NULL) {
        s_info_model = *model;
    }
}

void app_ui_set_game_model(const app_game_model_t *model)
{
    if (model != NULL) {
        s_game_model = *model;

        if (s_ui.ready && s_ui.current_page == APP_PAGE_GAME) {
            app_ui_page_game_update_model(&s_game_model);
        }
    }
}

void app_ui_set_footer_model(const app_footer_model_t *model)
{
    if (model == NULL) {
        return;
    }

    s_footer_model = *model;
    app_footer_bar_set_model(&s_footer_model);
}

void app_ui_game_show_hit_feedback(void)
{
    if (!s_ui.ready || s_ui.current_page != APP_PAGE_GAME) {
        return;
    }

    app_ui_page_game_show_hit_feedback();
}
