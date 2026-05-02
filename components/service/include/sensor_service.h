#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    SENSOR_STATUS_UNKNOWN = 0,
    SENSOR_STATUS_INIT,
    SENSOR_STATUS_OK,
    SENSOR_STATUS_NOT_FOUND,
    SENSOR_STATUS_ERROR,
} sensor_status_t;

typedef struct {
    sensor_status_t status;
    bool valid;

    float temperature_c;
    float humidity_percent;

    uint16_t device_id;
    int fail_count;
    int64_t updated_at_ms;

    char temp_text[16];
    char humidity_text[16];
    char env_text[32];
    char status_text[16];
} sensor_snapshot_t;

typedef void (*sensor_service_update_cb_t)(void *ctx);

const char *sensor_status_to_str(sensor_status_t status);

esp_err_t sensor_service_init(sensor_service_update_cb_t update_cb, void *ctx);
esp_err_t sensor_service_start(void);

void sensor_service_get_snapshot(sensor_snapshot_t *out);
bool sensor_service_is_ok(void);

#ifdef __cplusplus
}
#endif
