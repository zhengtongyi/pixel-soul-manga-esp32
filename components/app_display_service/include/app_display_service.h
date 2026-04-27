#pragma once

#include "esp_err.h"

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t app_display_service_init(void);
bool app_display_lock(uint32_t timeout_ms);
void app_display_unlock(void);

#ifdef __cplusplus
}
#endif
