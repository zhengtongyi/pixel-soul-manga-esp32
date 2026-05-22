#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    SD_SERVICE_STATUS_UNKNOWN = 0,
    SD_SERVICE_STATUS_INIT,
    SD_SERVICE_STATUS_READY,
    SD_SERVICE_STATUS_NOT_FOUND,
    SD_SERVICE_STATUS_ERROR,
} sd_service_status_t;

typedef struct {
    sd_service_status_t status;
    bool mounted;
    esp_err_t last_error;
    uint64_t capacity_bytes;
    char status_text[16];
} sd_service_snapshot_t;

esp_err_t sd_service_init(void);

void sd_service_get_snapshot(sd_service_snapshot_t *out);
bool sd_service_is_ready(void);

#ifdef __cplusplus
}
#endif
