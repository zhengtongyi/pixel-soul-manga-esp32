#include "app_ui.h"

#include "app_config.h"
#include "app_display_service.h"
#include "app_footer_bar.h"
#include "esp_log.h"
#include "lvgl.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

LV_FONT_DECLARE(pixel_soul_cn_16);
LV_FONT_DECLARE(pixel_soul_cn_20);
LV_FONT_DECLARE(pixel_soul_cn_24);
LV_FONT_DECLARE(pixel_soul_num_40);
LV_FONT_DECLARE(pixel_soul_num_50);
LV_FONT_DECLARE(pixel_soul_info_icon_26);
LV_FONT_DECLARE(pixel_soul_ai_icon_26);
LV_FONT_DECLARE(pixel_soul_home_icons_16);
LV_FONT_DECLARE(pixel_soul_home_icons_26);
LV_FONT_DECLARE(lv_font_montserrat_26);
LV_IMAGE_DECLARE(INFO_CAT);
LV_IMAGE_DECLARE(img_game_bg);
LV_IMAGE_DECLARE(img_game_muyu_hit);
LV_IMAGE_DECLARE(img_game_muyu_idle);
LV_IMAGE_DECLARE(img_home_pet_0_morning);
LV_IMAGE_DECLARE(img_home_pet_1_study_am);
LV_IMAGE_DECLARE(img_home_pet_2_lunch);
LV_IMAGE_DECLARE(img_home_pet_3_study_pm);
LV_IMAGE_DECLARE(img_home_pet_4_dinner);
LV_IMAGE_DECLARE(img_home_pet_5_fun);
LV_IMAGE_DECLARE(img_home_pet_6_sleep);

#define INFO_SYMBOL_SENSOR "\xEF\x8B\x89"  // U+F2C9, 62153
#define INFO_SYMBOL_GLOBE  "\xEF\x82\xAC"  // U+F0AC, 61612
#define INFO_SYMBOL_AI     "\xEE\x9F\x8F"  // U+E7CF, 59343
#define INFO_SYMBOL_MIC    "\xEF\x84\xB0"  // U+F130, 61744

#define HOME_SYMBOL_TEMP  "\xEF\x8B\x89"  // U+F2C9, 62153
#define HOME_SYMBOL_WATER "\xEF\x81\x83"  // U+F043, 61507
#define HOME_SYMBOL_STAR  "\xEF\x80\x85"  // U+F005, 61445

#define UI_STATUS_H      32
#define UI_CONTENT_X     6
#define UI_CONTENT_Y     34
#define UI_CONTENT_W     388
#define UI_CONTENT_H     212
#define UI_GAME_HIT_MS   700
#define UI_GAME_MAX_MERIT 999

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

typedef struct {
    lv_obj_t *muyu_img;
    lv_obj_t *merit_label;
    lv_timer_t *hit_timer;
    uint16_t merit_count;
} app_ui_game_ctx_t;

static const char *TAG = "ui";
static app_ui_ctx_t s_ui;
static app_ui_game_ctx_t s_game;

static void ui_disable_scroll(lv_obj_t *obj)
{
    lv_obj_clear_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
}

static void ui_apply_font(lv_obj_t *label, const lv_font_t *font)
{
    if (font != NULL) {
        lv_obj_set_style_text_font(label, font, 0);
    }
}

static lv_obj_t *create_plain_obj(lv_obj_t *parent)
{
    lv_obj_t *obj = lv_obj_create(parent);
    lv_obj_remove_style_all(obj);
    ui_disable_scroll(obj);
    return obj;
}

static lv_obj_t *ui_create_filled_rect(lv_obj_t *parent, int x, int y, int w, int h)
{
    lv_obj_t *rect = create_plain_obj(parent);
    lv_obj_set_pos(rect, x, y);
    lv_obj_set_size(rect, w, h);
    lv_obj_set_style_bg_color(rect, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(rect, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(rect, 0, 0);
    return rect;
}

static lv_obj_t *ui_create_frame(lv_obj_t *parent, int x, int y, int w, int h)
{
    lv_obj_t *frame = create_plain_obj(parent);
    lv_obj_set_pos(frame, x, y);
    lv_obj_set_size(frame, w, h);
    lv_obj_set_style_bg_color(frame, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(frame, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(frame, lv_color_black(), 0);
    lv_obj_set_style_border_width(frame, 2, 0);
    lv_obj_set_style_radius(frame, 4, 0);
    lv_obj_set_style_pad_all(frame, 0, 0);
    return frame;
}

static lv_obj_t *ui_create_border_overlay(lv_obj_t *parent, int x, int y, int w, int h)
{
    lv_obj_t *border = create_plain_obj(parent);
    lv_obj_set_pos(border, x, y);
    lv_obj_set_size(border, w, h);
    lv_obj_set_style_bg_opa(border, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_color(border, lv_color_black(), 0);
    lv_obj_set_style_border_width(border, 2, 0);
    lv_obj_set_style_radius(border, 4, 0);
    lv_obj_set_style_pad_all(border, 0, 0);
    return border;
}

static lv_obj_t *ui_create_card(lv_obj_t *parent, int x, int y, int w, int h)
{
    lv_obj_t *card = ui_create_frame(parent, x, y, w, h);
    lv_obj_set_style_pad_all(card, 6, 0);
    return card;
}

static void ui_create_hline(lv_obj_t *parent, int x, int y, int w)
{
    ui_create_filled_rect(parent, x, y, w, 2);
}

static void ui_create_dash_hline(lv_obj_t *parent, int x, int y, int w, int dash, int gap)
{
    for (int dx = 0; dx < w; dx += dash + gap) {
        int seg_w = dash;
        if (dx + seg_w > w) {
            seg_w = w - dx;
        }
        ui_create_filled_rect(parent, x + dx, y, seg_w, 2);
    }
}

static lv_obj_t *ui_create_label_with_font(lv_obj_t *parent, const char *text, int x, int y, const lv_font_t *font)
{
    lv_obj_t *label = lv_label_create(parent);
    lv_label_set_text(label, text);
    lv_obj_set_pos(label, x, y);
    lv_obj_set_style_text_color(label, lv_color_black(), 0);
    ui_apply_font(label, font);
    return label;
}

static lv_obj_t *ui_create_label_box_with_font(lv_obj_t *parent,
                                               const char *text,
                                               int x,
                                               int y,
                                               int w,
                                               int h,
                                               const lv_font_t *font,
                                               lv_text_align_t align)
{
    lv_obj_t *label = lv_label_create(parent);
    lv_label_set_text(label, text);
    lv_obj_set_pos(label, x, y);
    lv_obj_set_size(label, w, h);
    lv_label_set_long_mode(label, LV_LABEL_LONG_CLIP);
    lv_obj_set_style_text_align(label, align, 0);
    lv_obj_set_style_text_color(label, lv_color_black(), 0);
    ui_apply_font(label, font);
    return label;
}

static lv_obj_t *ui_create_label(lv_obj_t *parent, const char *text, int x, int y)
{
    return ui_create_label_with_font(parent, text, x, y, &pixel_soul_cn_20);
}

static lv_obj_t *ui_create_small_label(lv_obj_t *parent, const char *text, int x, int y)
{
    return ui_create_label_with_font(parent, text, x, y, &pixel_soul_cn_16);
}

static lv_obj_t *ui_create_center_label_with_font(lv_obj_t *parent, const char *text, const lv_font_t *font)
{
    lv_obj_t *label = lv_label_create(parent);
    lv_label_set_text(label, text);
    lv_obj_set_style_text_color(label, lv_color_black(), 0);
    ui_apply_font(label, font);
    lv_obj_center(label);
    return label;
}

static lv_obj_t *ui_create_center_label(lv_obj_t *parent, const char *text)
{
    return ui_create_center_label_with_font(parent, text, &pixel_soul_cn_20);
}

static lv_obj_t *ui_create_invert_label(lv_obj_t *parent, const char *text, int x, int y, int w, int h)
{
    lv_obj_t *box = create_plain_obj(parent);
    lv_obj_set_pos(box, x, y);
    lv_obj_set_size(box, w, h);
    lv_obj_set_style_bg_color(box, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(box, 0, 0);
    lv_obj_set_style_radius(box, 0, 0);
    lv_obj_set_style_pad_all(box, 2, 0);

    lv_obj_t *label = lv_label_create(box);
    lv_label_set_text(label, text);
    lv_obj_set_style_text_color(label, lv_color_white(), 0);
    ui_apply_font(label, &pixel_soul_cn_16);
    lv_obj_center(label);

    return box;
}

static void ui_draw_mascot_placeholder(lv_obj_t *parent, int x, int y)
{
    lv_obj_t *body = ui_create_card(parent, x + 20, y + 38, 64, 64);
    lv_obj_set_style_border_width(body, 3, 0);
    lv_obj_set_style_pad_all(body, 0, 0);

    ui_create_filled_rect(parent, x + 24, y + 24, 18, 18);
    ui_create_filled_rect(parent, x + 62, y + 24, 18, 18);
    ui_create_small_label(parent, "o  o", x + 38, y + 58);
    ui_create_small_label(parent, "w", x + 53, y + 76);
}

static void ui_draw_info_cat_image(lv_obj_t *parent, int x, int y)
{
    lv_obj_t *image = lv_image_create(parent);
    lv_image_set_src(image, &INFO_CAT);
    lv_obj_set_pos(image, x, y);
    ui_disable_scroll(image);
}

static void ui_game_hit_timer_cb(lv_timer_t *timer)
{
    if (s_ui.current_page == APP_PAGE_GAME && s_game.muyu_img != NULL) {
        lv_image_set_src(s_game.muyu_img, &img_game_muyu_idle);
    }

    lv_timer_pause(timer);
}

static void ui_game_clear_refs(void)
{
    if (s_game.hit_timer != NULL) {
        lv_timer_pause(s_game.hit_timer);
    }

    s_game.muyu_img = NULL;
    s_game.merit_label = NULL;
}

static void ui_update_status(app_page_t page)
{
    lv_label_set_text(s_ui.status_time_label, "10:25");
    lv_label_set_text(s_ui.status_page_label, app_page_to_str(page));
    lv_label_set_text(s_ui.status_wifi_label, LV_SYMBOL_WIFI);
    lv_label_set_text(s_ui.status_battery_label, LV_SYMBOL_BATTERY_FULL);
}

static lv_obj_t *ui_create_info_list(lv_obj_t *parent)
{
    lv_obj_t *list = create_plain_obj(parent);
    lv_obj_set_pos(list, 16, 8);
    lv_obj_set_size(list, 356, 194);
    lv_obj_set_style_bg_opa(list, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_all(list, 0, 0);
    lv_obj_set_style_pad_row(list, 0, 0);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(list,
                          LV_FLEX_ALIGN_SPACE_BETWEEN,
                          LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_START);
    return list;
}

static lv_obj_t *ui_create_info_cell(lv_obj_t *parent, int w)
{
    lv_obj_t *cell = create_plain_obj(parent);
    lv_obj_set_size(cell, w, 24);
    lv_obj_set_style_bg_opa(cell, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_all(cell, 0, 0);
    return cell;
}

static void ui_create_centered_cell_label(lv_obj_t *parent, const char *text, const lv_font_t *font)
{
    lv_obj_t *label = lv_label_create(parent);
    lv_label_set_text(label, text);
    lv_obj_set_style_text_color(label, lv_color_black(), 0);
    ui_apply_font(label, font);
    lv_obj_center(label);
}

static void ui_create_info_row_flex(lv_obj_t *list,
                                    const char *icon,
                                    const lv_font_t *icon_font,
                                    const char *name,
                                    const char *value,
                                    int line_w)
{
    lv_obj_t *row = create_plain_obj(list);
    lv_obj_set_size(row, 356, 24);
    lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_all(row, 0, 0);
    lv_obj_set_style_pad_column(row, 0, 0);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row,
                          LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);

    lv_obj_t *icon_cell = ui_create_info_cell(row, 44);
    ui_create_centered_cell_label(icon_cell,
                                  icon,
                                  icon_font != NULL ? icon_font : &lv_font_montserrat_26);

    lv_obj_t *name_cell = ui_create_info_cell(row, 92);
    ui_create_centered_cell_label(name_cell, name, &pixel_soul_cn_20);

    lv_obj_t *colon_cell = ui_create_info_cell(row, 24);
    ui_create_centered_cell_label(colon_cell, ":", &pixel_soul_cn_20);

    lv_obj_t *value_cell = ui_create_info_cell(row, 180);
    ui_create_centered_cell_label(value_cell, value, &pixel_soul_cn_20);

    if (line_w > 0) {
        lv_obj_t *line = ui_create_filled_rect(row, 0, 23, line_w, 2);
        lv_obj_add_flag(line, LV_OBJ_FLAG_IGNORE_LAYOUT);
    }
}

static void render_home(lv_obj_t *parent)
{
    lv_obj_t *pet = lv_image_create(parent);
    lv_image_set_src(pet, &img_home_pet_0_morning);
    lv_obj_set_pos(pet, 0, 3);
    ui_disable_scroll(pet);
    ui_create_border_overlay(parent, 0, 3, 206, 206);

    lv_obj_t *time_card = ui_create_frame(parent, 214, 3, 171, 112);
    lv_obj_t *time_stack = create_plain_obj(time_card);
    lv_obj_set_pos(time_stack, 12, 7);
    lv_obj_set_size(time_stack, 147, 100);
    lv_obj_set_style_bg_opa(time_stack, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_all(time_stack, 0, 0);
    lv_obj_set_style_pad_row(time_stack, 0, 0);
    lv_obj_set_flex_flow(time_stack, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(time_stack,
                          LV_FLEX_ALIGN_SPACE_EVENLY,
                          LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);

    lv_obj_t *star_row = create_plain_obj(time_stack);
    lv_obj_set_size(star_row, 147, 16);
    lv_obj_set_style_bg_opa(star_row, LV_OPA_TRANSP, 0);
    ui_create_hline(star_row, 9, 8, 42);
    ui_create_label_with_font(star_row, HOME_SYMBOL_STAR, 66, 0, &pixel_soul_home_icons_16);
    ui_create_hline(star_row, 96, 8, 42);

    ui_create_label_box_with_font(time_stack, "MON 06/16", 0, 0, 147, 22, &pixel_soul_cn_20, LV_TEXT_ALIGN_CENTER);

    lv_obj_t *dash_row = create_plain_obj(time_stack);
    lv_obj_set_size(dash_row, 147, 8);
    lv_obj_set_style_bg_opa(dash_row, LV_OPA_TRANSP, 0);
    ui_create_dash_hline(dash_row, 4, 3, 139, 7, 7);

    lv_obj_t *time_row = create_plain_obj(time_stack);
    lv_obj_set_size(time_row, 147, 52);
    lv_obj_set_style_bg_opa(time_row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_all(time_row, 0, 0);
    lv_obj_set_style_pad_column(time_row, 2, 0);
    lv_obj_set_flex_flow(time_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(time_row,
                          LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);

    ui_create_center_label_with_font(time_row, "10", &pixel_soul_num_50);
    ui_create_center_label_with_font(time_row, ":", &pixel_soul_cn_24);
    ui_create_center_label_with_font(time_row, "25", &pixel_soul_num_50);

    lv_obj_t *env_card = ui_create_frame(parent, 214, 119, 171, 90);
    ui_create_label_with_font(env_card, HOME_SYMBOL_TEMP, 16, 9, &pixel_soul_home_icons_26);
    ui_create_label_with_font(env_card, "温度", 48, 13, &pixel_soul_cn_20);
    ui_create_label_with_font(env_card, "28.4C", 98, 13, &pixel_soul_cn_20);
    ui_create_dash_hline(env_card, 22, 42, 128, 7, 8);
    ui_create_label_with_font(env_card, HOME_SYMBOL_WATER, 16, 51, &pixel_soul_home_icons_26);
    ui_create_label_with_font(env_card, "湿度", 48, 55, &pixel_soul_cn_20);
    ui_create_label_with_font(env_card, "45%", 108, 55, &pixel_soul_cn_20);
}

static void render_chat(lv_obj_t *parent)
{
    lv_obj_t *user = ui_create_card(parent, 8, 8, 240, 60);
    ui_create_invert_label(user, "YOU", 4, 4, 42, 20);
    ui_create_label(user, "浼氫笅闆ㄥ悧?", 12, 30);

    lv_obj_t *ai = ui_create_card(parent, 8, 80, 240, 60);
    ui_create_invert_label(ai, "AI", 4, 4, 42, 20);
    ui_create_label(ai, "璁板緱甯︿紴", 12, 30);

    lv_obj_t *pet = ui_create_card(parent, 256, 8, 122, 150);
    ui_draw_mascot_placeholder(pet, 8, 18);
    ui_create_small_label(pet, "...", 80, 18);
    ui_create_small_label(pet, "))", 90, 72);

    lv_obj_t *status = ui_create_card(parent, 70, 170, 248, 34);
    ui_create_center_label(status, "LISTENING...");
}

static void render_game(lv_obj_t *parent)
{
    lv_obj_t *bg = lv_image_create(parent);
    lv_image_set_src(bg, &img_game_bg);
    lv_obj_set_pos(bg, 29, 0);
    ui_disable_scroll(bg);

    lv_obj_t *muyu = lv_image_create(parent);
    lv_image_set_src(muyu, &img_game_muyu_idle);
    lv_obj_set_pos(muyu, 0, 75);
    ui_disable_scroll(muyu);

    s_game.muyu_img = muyu;
    s_game.merit_count = 0;
    s_game.merit_label = ui_create_label_with_font(parent, "功德+0", 150, 24, &pixel_soul_cn_24);

    if (s_game.hit_timer == NULL) {
        s_game.hit_timer = lv_timer_create(ui_game_hit_timer_cb, UI_GAME_HIT_MS, NULL);
    }
    lv_timer_pause(s_game.hit_timer);
}

static void render_info(lv_obj_t *parent)
{
    lv_obj_t *list = ui_create_info_list(parent);

    ui_create_info_row_flex(list, LV_SYMBOL_WIFI, NULL, "Wi-Fi", "Connected", 356);
    ui_create_info_row_flex(list, INFO_SYMBOL_GLOBE, &pixel_soul_info_icon_26, "IP", "192.168.1.23", 356);
    ui_create_info_row_flex(list, INFO_SYMBOL_AI, &pixel_soul_ai_icon_26, "AI", "Online", 356);
    ui_create_info_row_flex(list, INFO_SYMBOL_SENSOR, &pixel_soul_info_icon_26, "Sensor", "28.4C / 45%", 292);
    ui_create_info_row_flex(list, LV_SYMBOL_BATTERY_3, NULL, "Battery", "82%", 292);
    ui_create_info_row_flex(list, LV_SYMBOL_SD_CARD, NULL, "SD", "OK", 292);
    ui_create_info_row_flex(list, INFO_SYMBOL_MIC, &pixel_soul_info_icon_26, "Mic", "OK", 0);
    ui_draw_info_cat_image(parent, 294, 134);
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
        ui_create_center_label(s_ui.content, "UNKNOWN");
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
    lv_obj_set_size(s_ui.status_bar, APP_SCREEN_WIDTH, UI_STATUS_H);
    lv_obj_set_style_bg_color(s_ui.status_bar, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_ui.status_bar, LV_OPA_COVER, 0);

    s_ui.status_time_label = lv_label_create(s_ui.status_bar);
    lv_obj_set_pos(s_ui.status_time_label, 8, 2);
    lv_obj_set_style_text_color(s_ui.status_time_label, lv_color_white(), 0);
    ui_apply_font(s_ui.status_time_label, &pixel_soul_cn_24);

    s_ui.status_page_label = lv_label_create(s_ui.status_bar);
    lv_obj_set_pos(s_ui.status_page_label, 140, 2);
    lv_obj_set_size(s_ui.status_page_label, 120, 28);
    lv_obj_set_style_text_align(s_ui.status_page_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(s_ui.status_page_label, lv_color_white(), 0);
    ui_apply_font(s_ui.status_page_label, &pixel_soul_cn_24);

    s_ui.status_wifi_label = lv_label_create(s_ui.status_bar);
    lv_obj_set_pos(s_ui.status_wifi_label, 316, 1);
    lv_obj_set_size(s_ui.status_wifi_label, 32, UI_STATUS_H);
    lv_obj_set_style_text_align(s_ui.status_wifi_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(s_ui.status_wifi_label, lv_color_white(), 0);
    ui_apply_font(s_ui.status_wifi_label, &lv_font_montserrat_26);

    s_ui.status_battery_label = lv_label_create(s_ui.status_bar);
    lv_obj_set_pos(s_ui.status_battery_label, 356, 1);
    lv_obj_set_size(s_ui.status_battery_label, 36, UI_STATUS_H);
    lv_obj_set_style_text_align(s_ui.status_battery_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(s_ui.status_battery_label, lv_color_white(), 0);
    ui_apply_font(s_ui.status_battery_label, &lv_font_montserrat_26);

    s_ui.content = ui_create_frame(s_ui.screen, UI_CONTENT_X, UI_CONTENT_Y, UI_CONTENT_W, UI_CONTENT_H);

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

    ui_game_clear_refs();
    lv_obj_clean(s_ui.content);
    render_page_content(page);

    app_display_unlock();

    ESP_LOGI(TAG, "show page: %s", app_page_to_str(page));
}

void app_ui_game_add_merit(void)
{
    if (!s_ui.ready) {
        return;
    }

    if (!app_display_lock(APP_DISPLAY_LOCK_TIMEOUT_MS)) {
        ESP_LOGE(TAG, "game merit skipped: LVGL lock timeout");
        return;
    }

    if (s_ui.current_page != APP_PAGE_GAME || s_game.merit_label == NULL || s_game.muyu_img == NULL) {
        app_display_unlock();
        return;
    }

    if (s_game.merit_count < UI_GAME_MAX_MERIT) {
        s_game.merit_count++;
    }

    char text[24];
    snprintf(text, sizeof(text), "功德+%u", s_game.merit_count);
    lv_label_set_text(s_game.merit_label, text);
    ESP_LOGI(TAG, "merit=%u", s_game.merit_count);

    lv_image_set_src(s_game.muyu_img, &img_game_muyu_hit);
    if (s_game.hit_timer != NULL) {
        lv_timer_reset(s_game.hit_timer);
        lv_timer_resume(s_game.hit_timer);
    }

    app_display_unlock();
}
