#pragma once

#include "app_events.h"

#ifdef __cplusplus
extern "C" {
#endif

void app_data_flow_load_initial_snapshots(void);
void app_data_flow_handle_event(app_event_type_t type);
void app_data_flow_refresh_runtime_status(void);

#ifdef __cplusplus
}
#endif
