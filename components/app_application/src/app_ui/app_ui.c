#include "app_ui.h"

#include "app_footer_bar.h"
#include "app_ui_internal.h"
#include "display_config.h"
#include "display_service.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "app_game_page.h"
#include "app_home_page.h"
#include "app_info_page.h"

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#define UI_STATUS_H  32
#define UI_CONTENT_X 6
#define UI_CONTENT_Y 34
#define UI_CONTENT_W 388
#define UI_CONTENT_H 212

typedef struct {
    bool valid;
    app_page_t page;
    char time_text[8];
    char page_text[16];
    char wifi_text[8];
    char battery_text[8];
} app_status_render_cache_t;

typedef struct {
    lv_obj_t *screen;
    lv_obj_t *status_bar;
    lv_obj_t *status_time_label;
    lv_obj_t *status_page_label;
    lv_obj_t *status_wifi_label;
    lv_obj_t *status_battery_label;
    lv_obj_t *content;
    app_status_render_cache_t last_status;
    app_page_t current_page;
    bool page_rendered;
    bool ready;
} app_ui_ctx_t;

static const char *TAG = "ui";
static app_ui_ctx_t s_ui;

static void ui_set_label_text_if_changed(lv_obj_t *label,
                                         char *cached,
                                         size_t cached_size,
                                         const char *text,
                                         bool force)
{
    if (label == NULL || cached == NULL || cached_size == 0) {
        return;
    }

    text = text != NULL ? text : "";
    if (!force && strcmp(cached, text) == 0) {
        return;
    }

    lv_label_set_text(label, text);
    snprintf(cached, cached_size, "%s", text);
}

static void ui_update_status(app_page_t page, const app_status_model_t *model)
{
    const char *time_text = (model != NULL && model->time_text[0] != '\0') ? model->time_text : "--:--";
    const char *page_text = app_page_to_str(page);
    const char *wifi_text = (model != NULL && model->wifi_connected) ? LV_SYMBOL_WIFI : "";
    const char *battery_text = LV_SYMBOL_BATTERY_FULL;
    const bool force = !s_ui.last_status.valid;

    ui_set_label_text_if_changed(s_ui.status_time_label,
                                 s_ui.last_status.time_text,
                                 sizeof(s_ui.last_status.time_text),
                                 time_text,
                                 force);
    ui_set_label_text_if_changed(s_ui.status_page_label,
                                 s_ui.last_status.page_text,
                                 sizeof(s_ui.last_status.page_text),
                                 page_text,
                                 force || s_ui.last_status.page != page);
    ui_set_label_text_if_changed(s_ui.status_wifi_label,
                                 s_ui.last_status.wifi_text,
                                 sizeof(s_ui.last_status.wifi_text),
                                 wifi_text,
                                 force);
    ui_set_label_text_if_changed(s_ui.status_battery_label,
                                 s_ui.last_status.battery_text,
                                 sizeof(s_ui.last_status.battery_text),
                                 battery_text,
                                 force);
    s_ui.last_status.page = page;
    s_ui.last_status.valid = true;
}

static void render_page_content(app_page_t page,
                                const app_home_model_t *home,
                                const app_game_model_t *game,
                                const app_info_model_t *info)
{
    switch (page) {
    case APP_PAGE_HOME:
        app_home_page_render(s_ui.content, home);
        break;
    case APP_PAGE_GAME:
        app_game_page_render(s_ui.content, game);
        break;
    case APP_PAGE_INFO:
        app_info_page_render(s_ui.content, info);
        break;
    default:
        app_ui_create_center_label(s_ui.content, "UNKNOWN");
        break;
    }
}

static void ui_render_page_unlocked(app_page_t page,
                                    const app_home_model_t *home,
                                    const app_game_model_t *game,
                                    const app_info_model_t *info)
{
#if DISPLAY_UI_PERF_LOG_ENABLED
    const int64_t render_start_us = esp_timer_get_time();
#endif

    const bool page_changed = !s_ui.page_rendered || s_ui.current_page != page;
    lv_obj_set_style_border_width(s_ui.content, (page == APP_PAGE_HOME || page == APP_PAGE_GAME) ? 0 : 2, 0);

    if (!page_changed) {
        switch (page) {
        case APP_PAGE_HOME:
            app_home_page_update(home);
            return;
        case APP_PAGE_GAME:
            app_game_page_update_model(game);
            return;
        case APP_PAGE_INFO:
        default:
            break;
        }
    }

    app_home_page_reset_refs();
    app_game_page_reset_refs();
    lv_obj_clean(s_ui.content);
    render_page_content(page, home, game, info);
    s_ui.current_page = page;
    s_ui.page_rendered = true;

#if DISPLAY_UI_PERF_LOG_ENABLED
    const int64_t render_ms = (esp_timer_get_time() - render_start_us) / 1000;
    ESP_LOGI(TAG,
             "UI_PERF page=%s page_changed=%d ui_render_ms=%lld",
             app_page_to_str(page),
             page_changed ? 1 : 0,
             (long long)render_ms);
#endif

    ESP_LOGI(TAG, "render page: %s", app_page_to_str(page));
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
    s_ui.current_page = APP_PAGE_HOME;
    s_ui.page_rendered = false;

    esp_err_t footer_ret = app_footer_bar_create(s_ui.screen);
    if (footer_ret != ESP_OK) {
        display_unlock();
        return footer_ret;
    }

    s_ui.ready = true;

    display_unlock();

    ESP_LOGI(TAG, "ui init ok");
    return ESP_OK;
}

void app_ui_render_frame(app_page_t page,
                         const app_status_model_t *status,
                         const app_home_model_t *home,
                         const app_game_model_t *game,
                         const app_info_model_t *info,
                         const app_footer_model_t *footer)
{
    if (!s_ui.ready) {
        ESP_LOGE(TAG, "frame render skipped: ui not ready");
        return;
    }

    if (!display_lock(DISPLAY_LOCK_TIMEOUT_MS)) {
        ESP_LOGE(TAG, "frame render skipped: LVGL lock timeout");
        return;
    }

    ui_update_status(page, status);
    ui_render_page_unlocked(page, home, game, info);
    app_footer_bar_render_model_unlocked(page, footer);
    display_unlock();
}

void app_ui_render_status(app_page_t page, const app_status_model_t *model)
{
    if (!s_ui.ready) {
        return;
    }

    if (!display_lock(DISPLAY_LOCK_TIMEOUT_MS)) {
        ESP_LOGE(TAG, "status render skipped: LVGL lock timeout");
        return;
    }

    ui_update_status(page, model);
    display_unlock();
}

void app_ui_render_page(app_page_t page,
                        const app_home_model_t *home,
                        const app_game_model_t *game,
                        const app_info_model_t *info)
{
    if (!s_ui.ready) {
        ESP_LOGE(TAG, "page render skipped: ui not ready");
        return;
    }

    if (!display_lock(DISPLAY_LOCK_TIMEOUT_MS)) {
        ESP_LOGE(TAG, "page render skipped: LVGL lock timeout");
        return;
    }

    ui_render_page_unlocked(page, home, game, info);
    display_unlock();
}

void app_ui_render_footer(app_page_t page, const app_footer_model_t *model)
{
    if (!s_ui.ready || model == NULL) {
        return;
    }

    if (!display_lock(DISPLAY_LOCK_TIMEOUT_MS)) {
        ESP_LOGE(TAG, "footer render skipped: LVGL lock timeout");
        return;
    }

    app_footer_bar_render_model_unlocked(page, model);
    display_unlock();
}

void app_ui_update_game(const app_game_model_t *model)
{
    if (!s_ui.ready) {
        return;
    }

    if (!display_lock(DISPLAY_LOCK_TIMEOUT_MS)) {
        ESP_LOGE(TAG, "game update skipped: LVGL lock timeout");
        return;
    }

    app_game_page_update_model(model);
    display_unlock();
}

void app_ui_show_game_hit_feedback(void)
{
    if (!s_ui.ready) {
        return;
    }

    if (!display_lock(DISPLAY_LOCK_TIMEOUT_MS)) {
        ESP_LOGE(TAG, "game hit skipped: LVGL lock timeout");
        return;
    }

    (void)app_game_page_show_hit_feedback();
    display_unlock();
}
