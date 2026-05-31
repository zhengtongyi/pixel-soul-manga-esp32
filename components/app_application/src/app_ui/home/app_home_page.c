#include "app_home_page.h"

#include "display_config.h"

#include <string.h>

static lv_obj_t *s_home_pet_img;
static lv_obj_t *s_home_date_label;
static lv_obj_t *s_home_hour_label;
static lv_obj_t *s_home_minute_label;
static lv_obj_t *s_home_temp_label;
static lv_obj_t *s_home_humidity_label;
static app_home_pet_slot_t s_home_pet_slot = APP_HOME_PET_SLOT_UNKNOWN;

static const void *home_pet_get_img_src(app_home_pet_slot_t slot)
{
    switch (slot) {
    case APP_HOME_PET_SLOT_MORNING:
        return &img_home_pet_0_morning;
    case APP_HOME_PET_SLOT_STUDY_AM:
        return &img_home_pet_1_study_am;
    case APP_HOME_PET_SLOT_LUNCH:
        return &img_home_pet_2_lunch;
    case APP_HOME_PET_SLOT_STUDY_PM:
        return &img_home_pet_3_study_pm;
    case APP_HOME_PET_SLOT_DINNER:
        return &img_home_pet_4_dinner;
    case APP_HOME_PET_SLOT_FUN:
        return &img_home_pet_5_fun;
    case APP_HOME_PET_SLOT_SLEEP:
        return &img_home_pet_6_sleep;
    default:
        return &img_home_pet_1_study_am;
    }
}

void app_home_page_reset_refs(void)
{
    s_home_pet_img = NULL;
    s_home_date_label = NULL;
    s_home_hour_label = NULL;
    s_home_minute_label = NULL;
    s_home_temp_label = NULL;
    s_home_humidity_label = NULL;
    s_home_pet_slot = APP_HOME_PET_SLOT_UNKNOWN;
}

static void home_label_set_text_if_changed(lv_obj_t *label, const char *text)
{
    if (label == NULL || text == NULL) {
        return;
    }

    const char *current = lv_label_get_text(label);
    if (current != NULL && strcmp(current, text) == 0) {
        return;
    }

    lv_label_set_text(label, text);
}

void app_home_page_update_pet(app_home_pet_slot_t slot)
{
    if (s_home_pet_img == NULL || slot == s_home_pet_slot) {
        return;
    }

    s_home_pet_slot = slot;
    lv_image_set_src(s_home_pet_img, home_pet_get_img_src(slot));
}

void app_home_page_update(const app_home_model_t *view_model)
{
    const char *date_text = view_model != NULL ? view_model->date_text : "DATE N/A";
    const char *hour_text = view_model != NULL ? view_model->hour_text : "--";
    const char *minute_text = view_model != NULL ? view_model->minute_text : "--";
    const char *temp_text = view_model != NULL ? view_model->temp_text : "--.-C";
    const char *humidity_text = view_model != NULL ? view_model->humidity_text : "--%";
    app_home_pet_slot_t pet_slot = view_model != NULL ? view_model->pet_slot : APP_HOME_PET_SLOT_STUDY_AM;

    app_home_page_update_pet(pet_slot);
    home_label_set_text_if_changed(s_home_date_label, date_text);
    home_label_set_text_if_changed(s_home_hour_label, hour_text);
    home_label_set_text_if_changed(s_home_minute_label, minute_text);
    home_label_set_text_if_changed(s_home_temp_label, temp_text);
    home_label_set_text_if_changed(s_home_humidity_label, humidity_text);
}

void app_home_page_render(lv_obj_t *parent, const app_home_model_t *view_model)
{
    const char *date_text = view_model != NULL ? view_model->date_text : "DATE N/A";
    const char *hour_text = view_model != NULL ? view_model->hour_text : "--";
    const char *minute_text = view_model != NULL ? view_model->minute_text : "--";
    const char *temp_text = view_model != NULL ? view_model->temp_text : "--.-C";
    const char *humidity_text = view_model != NULL ? view_model->humidity_text : "--%";
    app_home_pet_slot_t pet_slot = view_model != NULL ? view_model->pet_slot : APP_HOME_PET_SLOT_STUDY_AM;

    lv_obj_t *pet = lv_image_create(parent);
    lv_image_set_src(pet, home_pet_get_img_src(pet_slot));
    lv_obj_set_pos(pet, 0, 3);
    app_ui_disable_scroll(pet);
    app_ui_create_border_overlay(parent, 0, 3, 206, 206);

    s_home_pet_img = pet;
    s_home_pet_slot = pet_slot;

    lv_obj_t *time_card = app_ui_create_frame(parent, 214, 3, 171, 112);
    lv_obj_t *time_stack = app_ui_create_plain_obj(time_card);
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

    lv_obj_t *star_row = app_ui_create_plain_obj(time_stack);
    lv_obj_set_size(star_row, 147, 16);
    lv_obj_set_style_bg_opa(star_row, LV_OPA_TRANSP, 0);
    app_ui_create_hline(star_row, 9, 8, 42);
    app_ui_create_label_with_font(star_row, HOME_SYMBOL_STAR, 66, 0, &pixel_soul_home_icons_16);
    app_ui_create_hline(star_row, 96, 8, 42);

    s_home_date_label = app_ui_create_label_box_with_font(time_stack,
                                                          date_text,
                                                          0,
                                                          0,
                                                          147,
                                                          22,
                                                          &pixel_soul_cn_20,
                                                          LV_TEXT_ALIGN_CENTER);

    lv_obj_t *dash_row = app_ui_create_plain_obj(time_stack);
    lv_obj_set_size(dash_row, 147, 8);
    lv_obj_set_style_bg_opa(dash_row, LV_OPA_TRANSP, 0);
    app_ui_create_dash_hline(dash_row, 4, 3, 139, 7, 7);

    lv_obj_t *time_row = app_ui_create_plain_obj(time_stack);
    lv_obj_set_size(time_row, 147, 52);
    lv_obj_set_style_bg_opa(time_row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_all(time_row, 0, 0);
    lv_obj_set_style_pad_column(time_row, 2, 0);
    lv_obj_set_flex_flow(time_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(time_row,
                          LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);

    s_home_hour_label = app_ui_create_center_label_with_font(time_row, hour_text, &pixel_soul_num_50);
    app_ui_create_center_label_with_font(time_row, ":", &pixel_soul_cn_24);
    s_home_minute_label = app_ui_create_center_label_with_font(time_row, minute_text, &pixel_soul_num_50);

    lv_obj_t *env_card = app_ui_create_frame(parent, 214, 119, 171, 90);
    app_ui_create_label_with_font(env_card, HOME_SYMBOL_TEMP, 16, 9, &pixel_soul_home_icons_26);
    app_ui_create_label_with_font(env_card, "温度", 48, 13, &pixel_soul_cn_20);
    s_home_temp_label = app_ui_create_label_with_font(env_card, temp_text, 98, 13, &pixel_soul_cn_20);
    app_ui_create_dash_hline(env_card, 22, 42, 128, 7, 8);
    app_ui_create_label_with_font(env_card, HOME_SYMBOL_WATER, 16, 51, &pixel_soul_home_icons_26);
    app_ui_create_label_with_font(env_card, "湿度", 48, 55, &pixel_soul_cn_20);
    s_home_humidity_label = app_ui_create_label_with_font(env_card, humidity_text, 108, 55, &pixel_soul_cn_20);
}
