#include "app_ui_internal.h"

void app_ui_disable_scroll(lv_obj_t *obj)
{
    lv_obj_clear_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
}

void app_ui_apply_font(lv_obj_t *label, const lv_font_t *font)
{
    if (font != NULL) {
        lv_obj_set_style_text_font(label, font, 0);
    }
}

lv_obj_t *app_ui_create_plain_obj(lv_obj_t *parent)
{
    lv_obj_t *obj = lv_obj_create(parent);
    lv_obj_remove_style_all(obj);
    app_ui_disable_scroll(obj);
    return obj;
}

lv_obj_t *app_ui_create_filled_rect(lv_obj_t *parent, int x, int y, int w, int h)
{
    lv_obj_t *rect = app_ui_create_plain_obj(parent);
    lv_obj_set_pos(rect, x, y);
    lv_obj_set_size(rect, w, h);
    lv_obj_set_style_bg_color(rect, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(rect, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(rect, 0, 0);
    return rect;
}

lv_obj_t *app_ui_create_frame(lv_obj_t *parent, int x, int y, int w, int h)
{
    lv_obj_t *frame = app_ui_create_plain_obj(parent);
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

lv_obj_t *app_ui_create_border_overlay(lv_obj_t *parent, int x, int y, int w, int h)
{
    lv_obj_t *border = app_ui_create_plain_obj(parent);
    lv_obj_set_pos(border, x, y);
    lv_obj_set_size(border, w, h);
    lv_obj_set_style_bg_opa(border, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_color(border, lv_color_black(), 0);
    lv_obj_set_style_border_width(border, 2, 0);
    lv_obj_set_style_radius(border, 4, 0);
    lv_obj_set_style_pad_all(border, 0, 0);
    return border;
}

void app_ui_create_hline(lv_obj_t *parent, int x, int y, int w)
{
    app_ui_create_filled_rect(parent, x, y, w, 2);
}

void app_ui_create_dash_hline(lv_obj_t *parent, int x, int y, int w, int dash, int gap)
{
    for (int dx = 0; dx < w; dx += dash + gap) {
        int seg_w = dash;
        if (dx + seg_w > w) {
            seg_w = w - dx;
        }
        app_ui_create_filled_rect(parent, x + dx, y, seg_w, 2);
    }
}

lv_obj_t *app_ui_create_label_with_font(lv_obj_t *parent, const char *text, int x, int y, const lv_font_t *font)
{
    lv_obj_t *label = lv_label_create(parent);
    lv_label_set_text(label, text);
    lv_obj_set_pos(label, x, y);
    lv_obj_set_style_text_color(label, lv_color_black(), 0);
    app_ui_apply_font(label, font);
    return label;
}

lv_obj_t *app_ui_create_label_box_with_font(lv_obj_t *parent,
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
    app_ui_apply_font(label, font);
    return label;
}

lv_obj_t *app_ui_create_center_label_with_font(lv_obj_t *parent, const char *text, const lv_font_t *font)
{
    lv_obj_t *label = lv_label_create(parent);
    lv_label_set_text(label, text);
    lv_obj_set_style_text_color(label, lv_color_black(), 0);
    app_ui_apply_font(label, font);
    lv_obj_center(label);
    return label;
}

lv_obj_t *app_ui_create_center_label(lv_obj_t *parent, const char *text)
{
    return app_ui_create_center_label_with_font(parent, text, &pixel_soul_cn_20);
}
