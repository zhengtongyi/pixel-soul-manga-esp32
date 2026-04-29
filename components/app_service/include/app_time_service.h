#pragma once

#include <stdbool.h>

#include "app_time_types.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t app_time_service_init(void);
esp_err_t app_time_service_start(void);

esp_err_t app_time_service_on_network_connected(void);
void app_time_service_on_network_disconnected(void);

void app_time_service_get_snapshot(app_time_snapshot_t *out);
bool app_time_service_is_valid(void);

#ifdef __cplusplus
}
#endif
