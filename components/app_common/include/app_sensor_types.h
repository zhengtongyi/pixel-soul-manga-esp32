#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    APP_SENSOR_STATUS_UNKNOWN = 0,
    APP_SENSOR_STATUS_INIT,
    APP_SENSOR_STATUS_OK,
    APP_SENSOR_STATUS_NOT_FOUND,
    APP_SENSOR_STATUS_ERROR,
} app_sensor_status_t;

typedef struct {
    app_sensor_status_t status;
    bool valid;

    float temperature_c;
    float humidity_percent;

    uint16_t device_id;
    int fail_count;
    int64_t updated_at_ms;

    char temp_text[16];       // "28.4C" / "--.-C"
    char humidity_text[16];   // "45%" / "--%"
    char env_text[32];        // "28.4C / 45%"
    char status_text[16];     // "OK" / "N/A" / "Error"
} app_sensor_snapshot_t;

const char *app_sensor_status_to_str(app_sensor_status_t status);

#ifdef __cplusplus
}
#endif
