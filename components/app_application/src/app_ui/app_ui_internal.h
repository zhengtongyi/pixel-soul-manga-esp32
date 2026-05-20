#pragma once

#include "app_types.h"
#include "app_view_models.h"
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

#define INFO_SYMBOL_SENSOR "\xEF\x8B\x89"
#define INFO_SYMBOL_GLOBE  "\xEF\x82\xAC"
#define INFO_SYMBOL_AI     "\xEE\x9F\x8F"
#define INFO_SYMBOL_MIC    "\xEF\x84\xB0"

#define HOME_SYMBOL_TEMP  "\xEF\x8B\x89"
#define HOME_SYMBOL_WATER "\xEF\x81\x83"
#define HOME_SYMBOL_STAR  "\xEF\x80\x85"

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

void app_ui_page_home_render(lv_obj_t *parent, const app_home_model_t *model);
void app_ui_page_home_reset_refs(void);
void app_ui_page_game_render(lv_obj_t *parent, const app_game_model_t *model);
void app_ui_page_info_render(lv_obj_t *parent, const app_info_model_t *model);
void app_ui_page_game_update_model(const app_game_model_t *model);
void app_ui_page_game_show_hit_feedback(void);
void app_ui_page_game_reset_refs(void);

#ifdef __cplusplus
}
#endif
