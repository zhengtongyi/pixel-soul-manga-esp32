#pragma once

#include "button_service.h"

#ifdef __cplusplus
extern "C" {
#endif

void app_nav_flow_next_page(void);
void app_nav_flow_go_home(void);
void app_nav_flow_refresh_data_bound_page(void);
void app_nav_flow_handle_key_button(button_action_t action);

#ifdef __cplusplus
}
#endif
