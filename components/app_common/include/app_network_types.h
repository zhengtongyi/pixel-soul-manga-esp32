#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    APP_NETWORK_STATUS_UNKNOWN = 0,
    APP_NETWORK_STATUS_INIT,
    APP_NETWORK_STATUS_CONNECTING,
    APP_NETWORK_STATUS_CONNECTED,
    APP_NETWORK_STATUS_DISCONNECTED,
    APP_NETWORK_STATUS_PROVISIONING,
    APP_NETWORK_STATUS_CONFIG_REQUIRED,
    APP_NETWORK_STATUS_ERROR,
} app_network_status_t;

typedef struct {
    app_network_status_t status;

    bool wifi_connected;
    bool has_ip;
    bool provisioning_active;

    char sta_ssid[33];
    char sta_ip[16];

    char ap_ssid[33];
    char ap_ip[16];
    char portal_url[48];

    char reason[48];
} app_network_snapshot_t;

const char *app_network_status_to_str(app_network_status_t status);

#ifdef __cplusplus
}
#endif
