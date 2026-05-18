#include "app_data_flow.h"

#include "app_nav_flow.h"
#include "app_page_manager.h"
#include "app_ui.h"
#include "network_service.h"
#include "sensor_service.h"
#include "time_service.h"

void app_data_flow_load_initial_snapshots(void)
{
    sensor_snapshot_t sensor_snap;
    sensor_service_get_snapshot(&sensor_snap);
    app_ui_set_sensor_snapshot(&sensor_snap);

    time_snapshot_t time_snap;
    time_service_get_snapshot(&time_snap);
    app_ui_set_time_snapshot(&time_snap);
}

void app_data_flow_handle_event(app_event_type_t type)
{
    /* Data flow 只做 snapshot 投影和跨服务联动，页面刷新统一走 nav flow。 */
    switch (type) {
    case APP_EVENT_SENSOR_UPDATED: {
        sensor_snapshot_t snap;
        sensor_service_get_snapshot(&snap);
        app_ui_set_sensor_snapshot(&snap);
        app_nav_flow_refresh_data_bound_page();
        break;
    }

    case APP_EVENT_TIME_UPDATED: {
        time_snapshot_t snap;
        time_service_get_snapshot(&snap);
        app_ui_set_time_snapshot(&snap);

        app_ui_refresh_status_bar(app_page_manager_get_current_page());
        app_nav_flow_refresh_data_bound_page();
        break;
    }

    case APP_EVENT_NETWORK_UPDATED: {
        const network_snapshot_t *snap = network_service_get_snapshot();
        if (snap != NULL) {
            app_ui_set_network_snapshot(snap);

            if (snap->status == NETWORK_STATUS_CONNECTED &&
                snap->wifi_connected &&
                snap->has_ip) {
                time_service_on_network_connected();
                time_service_refresh_snapshot();

                time_snapshot_t time_snap;
                time_service_get_snapshot(&time_snap);
                app_ui_set_time_snapshot(&time_snap);
            } else if (!snap->wifi_connected || !snap->has_ip) {
                time_service_on_network_disconnected();
            }
        }

        app_ui_refresh_status_bar(app_page_manager_get_current_page());
        app_nav_flow_refresh_data_bound_page();
        break;
    }

    default:
        break;
    }
}
