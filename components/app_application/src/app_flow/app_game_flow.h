#pragma once

#include "button_service.h"

#ifdef __cplusplus
extern "C" {
#endif

void app_game_flow_init(void);
void app_game_flow_handle_key_button(button_action_t action);

#ifdef __cplusplus
}
#endif
