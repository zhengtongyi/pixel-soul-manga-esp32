#include "app_ui_internal.h"

void app_ui_page_home_render(lv_obj_t *parent)
{
    const app_time_snapshot_t *time = app_ui_get_time_snapshot();
    const app_sensor_snapshot_t *sensor = app_ui_get_sensor_snapshot();

    const char *date_text = (time != NULL && time->valid) ? time->date_text : "DATE N/A";
    const char *hour_text = (time != NULL && time->valid) ? time->hour_text : "--";
    const char *minute_text = (time != NULL && time->valid) ? time->minute_text : "--";

    const char *temp_text = (sensor != NULL && sensor->valid) ? sensor->temp_text : "--.-C";
    const char *humidity_text = (sensor != NULL && sensor->valid) ? sensor->humidity_text : "--%";
    lv_obj_t *pet = lv_image_create(parent);
    lv_image_set_src(pet, &img_home_pet_0_morning);
    lv_obj_set_pos(pet, 0, 3);
    app_ui_disable_scroll(pet);
    app_ui_create_border_overlay(parent, 0, 3, 206, 206);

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

    app_ui_create_label_box_with_font(time_stack, date_text, 0, 0, 147, 22, &pixel_soul_cn_20, LV_TEXT_ALIGN_CENTER);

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

    app_ui_create_center_label_with_font(time_row, hour_text, &pixel_soul_num_50);
    app_ui_create_center_label_with_font(time_row, ":", &pixel_soul_cn_24);
    app_ui_create_center_label_with_font(time_row, minute_text, &pixel_soul_num_50);

    lv_obj_t *env_card = app_ui_create_frame(parent, 214, 119, 171, 90);
    app_ui_create_label_with_font(env_card, HOME_SYMBOL_TEMP, 16, 9, &pixel_soul_home_icons_26);
    app_ui_create_label_with_font(env_card, "温度", 48, 13, &pixel_soul_cn_20);
    app_ui_create_label_with_font(env_card, temp_text, 98, 13, &pixel_soul_cn_20);
    app_ui_create_dash_hline(env_card, 22, 42, 128, 7, 8);
    app_ui_create_label_with_font(env_card, HOME_SYMBOL_WATER, 16, 51, &pixel_soul_home_icons_26);
    app_ui_create_label_with_font(env_card, "湿度", 48, 55, &pixel_soul_cn_20);
    app_ui_create_label_with_font(env_card, humidity_text, 108, 55, &pixel_soul_cn_20);
}
