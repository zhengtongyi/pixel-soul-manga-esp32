#pragma once

#include "app_event_bus.h"
#include "app_types.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t app_page_manager_init(void);

void app_page_manager_next_page(void);
void app_page_manager_go_home(void);
void app_page_manager_handle_key_button(app_button_action_t action);
void app_page_manager_refresh(void);
app_page_t app_page_manager_get_current_page(void);

#ifdef __cplusplus
}
#endif
