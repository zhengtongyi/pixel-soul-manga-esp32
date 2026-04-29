#pragma once

#include "app_network_types.h"
#include "app_sensor_types.h"
#include "app_time_types.h"
#include "app_types.h"
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

#define INFO_SYMBOL_SENSOR "\xEF\x8B\x89"  // U+F2C9, 62153
#define INFO_SYMBOL_GLOBE  "\xEF\x82\xAC"  // U+F0AC, 61612
#define INFO_SYMBOL_AI     "\xEE\x9F\x8F"  // U+E7CF, 59343
#define INFO_SYMBOL_MIC    "\xEF\x84\xB0"  // U+F130, 61744

#define HOME_SYMBOL_TEMP  "\xEF\x8B\x89"  // U+F2C9, 62153
#define HOME_SYMBOL_WATER "\xEF\x81\x83"  // U+F043, 61507
#define HOME_SYMBOL_STAR  "\xEF\x80\x85"  // U+F005, 61445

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

void app_ui_disable_scroll(lv_obj_t *obj);
void app_ui_apply_font(lv_obj_t *label, const lv_font_t *font);
lv_obj_t *app_ui_create_plain_obj(lv_obj_t *parent);
lv_obj_t *app_ui_create_filled_rect(lv_obj_t *parent, int x, int y, int w, int h);
lv_obj_t *app_ui_create_frame(lv_obj_t *parent, int x, int y, int w, int h);
lv_obj_t *app_ui_create_border_overlay(lv_obj_t *parent, int x, int y, int w, int h);
void app_ui_create_hline(lv_obj_t *parent, int x, int y, int w);
void app_ui_create_dash_hline(lv_obj_t *parent, int x, int y, int w, int dash, int gap);
lv_obj_t *app_ui_create_label_with_font(lv_obj_t *parent, const char *text, int x, int y, const lv_font_t *font);
lv_obj_t *app_ui_create_label_box_with_font(lv_obj_t *parent,
                                            const char *text,
                                            int x,
                                            int y,
                                            int w,
                                            int h,
                                            const lv_font_t *font,
                                            lv_text_align_t align);
lv_obj_t *app_ui_create_center_label_with_font(lv_obj_t *parent, const char *text, const lv_font_t *font);
lv_obj_t *app_ui_create_center_label(lv_obj_t *parent, const char *text);

void app_ui_page_home_render(lv_obj_t *parent);
void app_ui_page_game_render(lv_obj_t *parent);
void app_ui_page_info_render(lv_obj_t *parent);
void app_ui_page_game_add_merit(void);
void app_ui_page_game_reset_refs(void);

const app_network_snapshot_t *app_ui_get_network_snapshot(void);
const app_sensor_snapshot_t *app_ui_get_sensor_snapshot(void);
const app_time_snapshot_t *app_ui_get_time_snapshot(void);

#ifdef __cplusplus
}
#endif
