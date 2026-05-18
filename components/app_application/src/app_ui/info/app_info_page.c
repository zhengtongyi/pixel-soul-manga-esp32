#include "app_info_page.h"

static lv_obj_t *create_info_list(lv_obj_t *parent)
{
    lv_obj_t *list = app_ui_create_plain_obj(parent);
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

static lv_obj_t *create_info_cell(lv_obj_t *parent, int w)
{
    lv_obj_t *cell = app_ui_create_plain_obj(parent);
    lv_obj_set_size(cell, w, 24);
    lv_obj_set_style_bg_opa(cell, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_all(cell, 0, 0);
    return cell;
}

static void create_centered_cell_label(lv_obj_t *parent, const char *text, const lv_font_t *font)
{
    lv_obj_t *label = lv_label_create(parent);
    lv_label_set_text(label, text);
    lv_obj_set_style_text_color(label, lv_color_black(), 0);
    app_ui_apply_font(label, font);
    lv_obj_center(label);
}

static void create_info_row_flex(lv_obj_t *list,
                                 const char *icon,
                                 const lv_font_t *icon_font,
                                 const char *name,
                                 const char *value,
                                 int line_w)
{
    lv_obj_t *row = app_ui_create_plain_obj(list);
    lv_obj_set_size(row, 356, 24);
    lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_all(row, 0, 0);
    lv_obj_set_style_pad_column(row, 0, 0);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row,
                          LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);

    lv_obj_t *icon_cell = create_info_cell(row, 44);
    create_centered_cell_label(icon_cell,
                               icon,
                               icon_font != NULL ? icon_font : &lv_font_montserrat_26);

    lv_obj_t *name_cell = create_info_cell(row, 92);
    create_centered_cell_label(name_cell, name, &pixel_soul_cn_20);

    lv_obj_t *colon_cell = create_info_cell(row, 24);
    create_centered_cell_label(colon_cell, ":", &pixel_soul_cn_20);

    lv_obj_t *value_cell = create_info_cell(row, 180);
    create_centered_cell_label(value_cell, value, &pixel_soul_cn_20);

    if (line_w > 0) {
        lv_obj_t *line = app_ui_create_filled_rect(row, 0, 23, line_w, 2);
        lv_obj_add_flag(line, LV_OBJ_FLAG_IGNORE_LAYOUT);
    }
}

static void draw_info_cat_image(lv_obj_t *parent, int x, int y)
{
    lv_obj_t *image = lv_image_create(parent);
    lv_image_set_src(image, &INFO_CAT);
    lv_obj_set_pos(image, x, y);
    app_ui_disable_scroll(image);
}

void app_info_page_render(lv_obj_t *parent, const app_info_model_t *view_model)
{
    const char *wifi_text = view_model != NULL ? view_model->wifi_text : "Disconnected";
    const char *ip_text = view_model != NULL ? view_model->ip_text : "--.--.--.--";
    const char *ai_text = view_model != NULL ? view_model->ai_text : "Offline";
    const char *sr_text = view_model != NULL ? view_model->sr_text : "N/A";
    const char *time_text = view_model != NULL ? view_model->time_text : "N/A";
    const char *mic_text = view_model != NULL ? view_model->mic_text : "N/A";
    const char *sensor_text = view_model != NULL ? view_model->sensor_text : "N/A";
    lv_obj_t *list = create_info_list(parent);

    create_info_row_flex(list, LV_SYMBOL_WIFI, NULL, "Wi-Fi", wifi_text, 356);
    create_info_row_flex(list, INFO_SYMBOL_GLOBE, &pixel_soul_info_icon_26, "IP", ip_text, 356);
    create_info_row_flex(list, INFO_SYMBOL_AI, &pixel_soul_ai_icon_26, "AI", ai_text, 356);
    create_info_row_flex(list, INFO_SYMBOL_AI, &pixel_soul_ai_icon_26, "SR", sr_text, 292);
    create_info_row_flex(list, INFO_SYMBOL_SENSOR, &pixel_soul_info_icon_26, "Sensor", sensor_text, 292);
    create_info_row_flex(list, LV_SYMBOL_BELL, NULL, "Time", time_text, 292);
    create_info_row_flex(list, INFO_SYMBOL_MIC, &pixel_soul_info_icon_26, "Mic", mic_text, 0);
    draw_info_cat_image(parent, 294, 134);
}
