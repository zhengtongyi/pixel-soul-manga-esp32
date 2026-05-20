#include "network_service.h"

const char *network_status_to_str(network_status_t status)
{
    switch (status) {
    case NETWORK_STATUS_UNKNOWN:
        return "UNKNOWN";
    case NETWORK_STATUS_INIT:
        return "INIT";
    case NETWORK_STATUS_CONNECTING:
        return "CONNECTING";
    case NETWORK_STATUS_CONNECTED:
        return "CONNECTED";
    case NETWORK_STATUS_DISCONNECTED:
        return "DISCONNECTED";
    case NETWORK_STATUS_PROVISIONING:
        return "PROVISIONING";
    case NETWORK_STATUS_CONFIG_REQUIRED:
        return "CONFIG_REQUIRED";
    case NETWORK_STATUS_ERROR:
        return "ERROR";
    default:
        return "INVALID";
    }
}
