#include "app_ui_internal.h"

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

static const char *info_ai_status_from_network(const app_network_snapshot_t *net)
{
    if (net == NULL) {
        return "N/A";
    }

    if (net->status == APP_NETWORK_STATUS_CONNECTED &&
        net->wifi_connected &&
        net->has_ip) {
        return "Ready";
    }

    if (net->status == APP_NETWORK_STATUS_PROVISIONING ||
        net->status == APP_NETWORK_STATUS_CONFIG_REQUIRED ||
        net->provisioning_active) {
        return "Setup Wi-Fi";
    }

    return "Offline";
}

void app_ui_page_info_render(lv_obj_t *parent)
{
    const app_network_snapshot_t *net = app_ui_get_network_snapshot();
    const app_sensor_snapshot_t *sensor = app_ui_get_sensor_snapshot();
    const char *sensor_text = "N/A";
    if (sensor != NULL) {
        if (sensor->valid) {
            sensor_text = sensor->env_text;
        } else if (sensor->status == APP_SENSOR_STATUS_ERROR) {
            sensor_text = "Error";
        } else {
            sensor_text = "N/A";
        }
    }

    const char *wifi_text = "Disconnected";
    const char *ip_text = "--.--.--.--";
    const char *ai_text = info_ai_status_from_network(net);

    if (net != NULL) {
        if (net->status == APP_NETWORK_STATUS_CONNECTED ||
            (net->wifi_connected && net->has_ip)) {
            wifi_text = net->sta_ssid[0] ? net->sta_ssid : "Connected";
            ip_text   = net->has_ip && net->sta_ip[0] ? net->sta_ip : "--.--.--.--";
        } else if (net->status == APP_NETWORK_STATUS_CONNECTING) {
            wifi_text = "Connecting...";
            ip_text   = "--.--.--.--";
        } else if (net->status == APP_NETWORK_STATUS_PROVISIONING ||
                   net->provisioning_active) {
            wifi_text = net->ap_ssid[0] ? net->ap_ssid : "PixelSoul-AP";
            ip_text   = net->ap_ip[0] ? net->ap_ip : "192.168.4.1";
        }
    }

    lv_obj_t *list = create_info_list(parent);

    create_info_row_flex(list, LV_SYMBOL_WIFI, NULL, "Wi-Fi", wifi_text, 356);
    create_info_row_flex(list, INFO_SYMBOL_GLOBE, &pixel_soul_info_icon_26, "IP", ip_text, 356);
    create_info_row_flex(list, INFO_SYMBOL_AI, &pixel_soul_ai_icon_26, "AI", ai_text, 356);
    create_info_row_flex(list, INFO_SYMBOL_SENSOR, &pixel_soul_info_icon_26, "Sensor", sensor_text, 292);
    create_info_row_flex(list, LV_SYMBOL_BATTERY_3, NULL, "Battery", "82%", 292);
    create_info_row_flex(list, LV_SYMBOL_SD_CARD, NULL, "SD", "OK", 292);
    create_info_row_flex(list, INFO_SYMBOL_MIC, &pixel_soul_info_icon_26, "Mic", "OK", 0);
    draw_info_cat_image(parent, 294, 134);
}
