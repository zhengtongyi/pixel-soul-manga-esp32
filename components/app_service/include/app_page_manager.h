#pragma once

#include "app_event_bus.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t app_page_manager_init(void);
void app_page_manager_handle_event(const app_event_t *event);

#ifdef __cplusplus
}
#endif
