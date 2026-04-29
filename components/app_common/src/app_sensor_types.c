#include "app_sensor_types.h"

const char *app_sensor_status_to_str(app_sensor_status_t status)
{
    switch (status) {
    case APP_SENSOR_STATUS_INIT:
        return "INIT";
    case APP_SENSOR_STATUS_OK:
        return "OK";
    case APP_SENSOR_STATUS_NOT_FOUND:
        return "NOT_FOUND";
    case APP_SENSOR_STATUS_ERROR:
        return "ERROR";
    case APP_SENSOR_STATUS_UNKNOWN:
    default:
        return "UNKNOWN";
    }
}
