#include "sensor_service.h"

const char *sensor_status_to_str(sensor_status_t status)
{
    switch (status) {
    case SENSOR_STATUS_INIT:
        return "INIT";
    case SENSOR_STATUS_OK:
        return "OK";
    case SENSOR_STATUS_NOT_FOUND:
        return "NOT_FOUND";
    case SENSOR_STATUS_ERROR:
        return "ERROR";
    case SENSOR_STATUS_UNKNOWN:
    default:
        return "UNKNOWN";
    }
}
