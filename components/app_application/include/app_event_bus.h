#pragma once

#include <stdbool.h>

#include "app_events.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t app_event_bus_init(void);
esp_err_t app_event_bus_post(const app_event_t *event);
bool app_event_bus_receive(app_event_t *event, uint32_t timeout_ms);

#ifdef __cplusplus
}
#endif
