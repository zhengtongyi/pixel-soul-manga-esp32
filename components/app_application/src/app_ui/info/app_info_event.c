#include "app_info_event.h"

#include "app_info_page.h"
#include "app_ui.h"

static const char *info_ai_status_from_network(const network_snapshot_t *net)
{
    if (net == NULL) {
        return "N/A";
    }

    if (net->status == NETWORK_STATUS_CONNECTED &&
        net->wifi_connected &&
        net->has_ip) {
        return "Ready";
    }

    if (net->status == NETWORK_STATUS_PROVISIONING ||
        net->status == NETWORK_STATUS_CONFIG_REQUIRED ||
        net->provisioning_active) {
        return "Setup Wi-Fi";
    }

    return "Offline";
}

static app_info_view_model_t info_build_view_model(void)
{
    const network_snapshot_t *net = app_ui_get_network_snapshot();
    const sensor_snapshot_t *sensor = app_ui_get_sensor_snapshot();

    app_info_view_model_t view_model = {
        .wifi_text = "Disconnected",
        .ip_text = "--.--.--.--",
        .ai_text = info_ai_status_from_network(net),
        .sensor_text = "N/A",
    };

    if (sensor != NULL) {
        if (sensor->valid) {
            view_model.sensor_text = sensor->env_text;
        } else if (sensor->status == SENSOR_STATUS_ERROR) {
            view_model.sensor_text = "Error";
        }
    }

    if (net != NULL) {
        if (net->status == NETWORK_STATUS_CONNECTED ||
            (net->wifi_connected && net->has_ip)) {
            view_model.wifi_text = net->sta_ssid[0] ? net->sta_ssid : "Connected";
            view_model.ip_text = net->has_ip && net->sta_ip[0] ? net->sta_ip : "--.--.--.--";
        } else if (net->status == NETWORK_STATUS_CONNECTING) {
            view_model.wifi_text = "Connecting...";
        } else if (net->status == NETWORK_STATUS_PROVISIONING ||
                   net->provisioning_active) {
            view_model.wifi_text = net->ap_ssid[0] ? net->ap_ssid : "PixelSoul-AP";
            view_model.ip_text = net->ap_ip[0] ? net->ap_ip : "192.168.4.1";
        }
    }

    return view_model;
}

void app_ui_page_info_render(lv_obj_t *parent)
{
    app_info_view_model_t view_model = info_build_view_model();
    app_info_page_render(parent, &view_model);
}
