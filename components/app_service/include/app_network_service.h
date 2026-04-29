#pragma once

#include <stdbool.h>
#include "esp_err.h"
#include "app_network_types.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t app_network_service_init(void);
esp_err_t app_network_service_start_async(void);
void     app_network_service_stop(void);

esp_err_t app_network_service_start_provisioning(void);
esp_err_t app_network_service_stop_provisioning(void);
esp_err_t app_network_service_reset_credentials(void);

esp_err_t app_network_service_connect(const char *ssid, const char *password);

const app_network_snapshot_t *app_network_service_get_snapshot(void);
bool app_network_service_is_connected(void);

#ifdef __cplusplus
}
#endif
