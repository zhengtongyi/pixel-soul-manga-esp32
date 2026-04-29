#pragma once

#include <stdbool.h>

#include "app_sensor_types.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t app_sensor_service_init(void);
esp_err_t app_sensor_service_start(void);

void app_sensor_service_get_snapshot(app_sensor_snapshot_t *out);
bool app_sensor_service_is_ok(void);

#ifdef __cplusplus
}
#endif
