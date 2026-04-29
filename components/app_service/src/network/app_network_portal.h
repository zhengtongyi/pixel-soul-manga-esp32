#pragma once

#include <stdbool.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef esp_err_t (*app_network_connect_fn)(const char *ssid, const char *password, void *ctx);

esp_err_t app_network_portal_start(app_network_connect_fn on_connect, void *ctx);
esp_err_t app_network_portal_stop(void);
bool app_network_portal_is_running(void);
void app_network_portal_set_connected_info(const char *ssid, const char *ip);
void app_network_portal_set_connect_status(const char *status, const char *message);

#ifdef __cplusplus
}
#endif
