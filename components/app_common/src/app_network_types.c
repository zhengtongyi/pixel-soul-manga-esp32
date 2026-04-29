#include "app_network_types.h"

const char *app_network_status_to_str(app_network_status_t status)
{
    switch (status) {
    case APP_NETWORK_STATUS_UNKNOWN:
        return "UNKNOWN";
    case APP_NETWORK_STATUS_INIT:
        return "INIT";
    case APP_NETWORK_STATUS_CONNECTING:
        return "CONNECTING";
    case APP_NETWORK_STATUS_CONNECTED:
        return "CONNECTED";
    case APP_NETWORK_STATUS_DISCONNECTED:
        return "DISCONNECTED";
    case APP_NETWORK_STATUS_PROVISIONING:
        return "PROVISIONING";
    case APP_NETWORK_STATUS_CONFIG_REQUIRED:
        return "CONFIG_REQUIRED";
    case APP_NETWORK_STATUS_ERROR:
        return "ERROR";
    default:
        return "INVALID";
    }
}
