#pragma once

#include "app_types.h"
#include "esp_err.h"
#include "network_service.h"
#include "sensor_service.h"
#include "time_service.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t app_ui_init(void);
void app_ui_show_page(app_page_t page);
void app_ui_game_add_merit(void);
void app_ui_refresh_status_bar(app_page_t page);
void app_ui_set_network_snapshot(const network_snapshot_t *snapshot);
void app_ui_set_sensor_snapshot(const sensor_snapshot_t *snapshot);
void app_ui_set_time_snapshot(const time_snapshot_t *snapshot);
const network_snapshot_t *app_ui_get_network_snapshot(void);
const sensor_snapshot_t *app_ui_get_sensor_snapshot(void);
const time_snapshot_t *app_ui_get_time_snapshot(void);

#ifdef __cplusplus
}
#endif
