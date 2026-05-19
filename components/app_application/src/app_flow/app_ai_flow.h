#pragma once

#include "ai_service.h"
#include "app_events.h"
#include "sr_service.h"

#ifdef __cplusplus
extern "C" {
#endif

void app_ai_flow_activate(void);
void app_ai_flow_deactivate(void);
void app_ai_flow_on_ai_service_event(ai_service_event_t ai_event);
void app_ai_flow_on_sr_service_event(sr_service_event_t sr_event);
void app_ai_flow_handle_event(app_event_type_t type);
void app_ai_flow_poll(void);

#ifdef __cplusplus
}
#endif
