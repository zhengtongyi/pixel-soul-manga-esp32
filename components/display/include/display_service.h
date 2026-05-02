#pragma once

#include "esp_err.h"

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t display_service_init(void);
bool display_lock(uint32_t timeout_ms);
void display_unlock(void);

#ifdef __cplusplus
}
#endif
