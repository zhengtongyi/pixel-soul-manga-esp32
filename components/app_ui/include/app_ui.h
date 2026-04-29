#pragma once

#include "app_network_types.h"
#include "app_sensor_types.h"
#include "app_time_types.h"
#include "app_types.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t app_ui_init(void);
void app_ui_show_page(app_page_t page);
void app_ui_game_add_merit(void);
void app_ui_refresh_status_bar(app_page_t page);
void app_ui_set_network_snapshot(const app_network_snapshot_t *snapshot);
void app_ui_set_sensor_snapshot(const app_sensor_snapshot_t *snapshot);
void app_ui_set_time_snapshot(const app_time_snapshot_t *snapshot);

#ifdef __cplusplus
}
#endif
