#include "app_ui.h"

#include "app_config.h"
#include "app_display_service.h"
#include "esp_log.h"
#include "lvgl.h"

#include <stdbool.h>

typedef struct {
    lv_obj_t *screen;
    lv_obj_t *status_bar;
    lv_obj_t *status_label;
    lv_obj_t *content;
    lv_obj_t *footer_bar;
    lv_obj_t *footer_label;
    app_page_t current_page;
    bool ready;
} app_ui_ctx_t;

static const char *TAG = "ui";
static app_ui_ctx_t s_ui;

static const char *footer_for_page(app_page_t page)
{
    switch (page) {
    case APP_PAGE_CHAT:
        return "KEY CONTINUE        BOOT BACK";
    case APP_PAGE_GAME:
        return "KEY NEXT/TAP        BOOT CHAT";
    case APP_PAGE_INFO:
        return "KEY NEXT            BOOT CHAT";
    case APP_PAGE_HOME:
    default:
        return "KEY NEXT            BOOT CHAT";
    }
}

static lv_obj_t *create_plain_obj(lv_obj_t *parent)
{
    lv_obj_t *obj = lv_obj_create(parent);
    lv_obj_remove_style_all(obj);
    return obj;
}

static void render_center_title(lv_obj_t *parent, const char *title)
{
    lv_obj_t *label = lv_label_create(parent);
    lv_label_set_text(label, title);
    lv_obj_set_style_text_color(label, lv_color_black(), 0);
    lv_obj_center(label);
}

static void render_home(lv_obj_t *parent)
{
    render_center_title(parent, "HOME");
}

static void render_chat(lv_obj_t *parent)
{
    render_center_title(parent, "CHAT");
}

static void render_game(lv_obj_t *parent)
{
    render_center_title(parent, "GAME");
}

static void render_info(lv_obj_t *parent)
{
    render_center_title(parent, "INFO");
}

static void render_page_content(app_page_t page)
{
    switch (page) {
    case APP_PAGE_HOME:
        render_home(s_ui.content);
        break;
    case APP_PAGE_CHAT:
        render_chat(s_ui.content);
        break;
    case APP_PAGE_GAME:
        render_game(s_ui.content);
        break;
    case APP_PAGE_INFO:
        render_info(s_ui.content);
        break;
    default:
        render_center_title(s_ui.content, "UNKNOWN");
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

    s_ui.status_bar = create_plain_obj(s_ui.screen);
    lv_obj_set_pos(s_ui.status_bar, 0, 0);
    lv_obj_set_size(s_ui.status_bar, APP_SCREEN_WIDTH, 32);
    lv_obj_set_style_bg_color(s_ui.status_bar, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_ui.status_bar, LV_OPA_COVER, 0);

    s_ui.status_label = lv_label_create(s_ui.status_bar);
    lv_obj_set_style_text_color(s_ui.status_label, lv_color_white(), 0);
    lv_obj_align(s_ui.status_label, LV_ALIGN_CENTER, 0, 0);

    s_ui.content = create_plain_obj(s_ui.screen);
    lv_obj_set_pos(s_ui.content, 0, 32);
    lv_obj_set_size(s_ui.content, APP_SCREEN_WIDTH, APP_SCREEN_HEIGHT - 32 - 44);
    lv_obj_set_style_bg_color(s_ui.content, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(s_ui.content, LV_OPA_COVER, 0);

    s_ui.footer_bar = create_plain_obj(s_ui.screen);
    lv_obj_set_pos(s_ui.footer_bar, 0, APP_SCREEN_HEIGHT - 44);
    lv_obj_set_size(s_ui.footer_bar, APP_SCREEN_WIDTH, 44);
    lv_obj_set_style_bg_color(s_ui.footer_bar, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_ui.footer_bar, LV_OPA_COVER, 0);

    s_ui.footer_label = lv_label_create(s_ui.footer_bar);
    lv_obj_set_style_text_color(s_ui.footer_label, lv_color_white(), 0);
    lv_obj_align(s_ui.footer_label, LV_ALIGN_CENTER, 0, 0);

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

    lv_label_set_text_fmt(s_ui.status_label, "PIXEL SOUL        %s", app_page_to_str(page));
    lv_label_set_text(s_ui.footer_label, footer_for_page(page));

    lv_obj_clean(s_ui.content);
    render_page_content(page);

    app_display_unlock();

    ESP_LOGI(TAG, "show page: %s", app_page_to_str(page));
}
