#pragma once

#include <stdbool.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    NETWORK_STATUS_UNKNOWN = 0,
    NETWORK_STATUS_INIT,
    NETWORK_STATUS_CONNECTING,
    NETWORK_STATUS_CONNECTED,
    NETWORK_STATUS_DISCONNECTED,
    NETWORK_STATUS_PROVISIONING,
    NETWORK_STATUS_CONFIG_REQUIRED,
    NETWORK_STATUS_ERROR,
} network_status_t;

typedef struct {
    network_status_t status;

    bool wifi_connected;
    bool has_ip;
    bool provisioning_active;

    char sta_ssid[33];
    char sta_ip[16];

    char ap_ssid[33];
    char ap_ip[16];
    char portal_url[48];

    char reason[48];
} network_snapshot_t;

typedef void (*network_service_update_cb_t)(void *ctx);

const char *network_status_to_str(network_status_t status);

esp_err_t network_service_init(network_service_update_cb_t update_cb, void *ctx);
esp_err_t network_service_start_async(void);
void network_service_stop(void);

esp_err_t network_service_start_provisioning(void);
esp_err_t network_service_stop_provisioning(void);
esp_err_t network_service_reset_credentials(void);

esp_err_t network_service_connect(const char *ssid, const char *password);

const network_snapshot_t *network_service_get_snapshot(void);
bool network_service_is_connected(void);

#ifdef __cplusplus
}
#endif
