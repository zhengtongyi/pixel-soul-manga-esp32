#pragma once

#include "button_service.h"

#ifdef __cplusplus
extern "C" {
#endif

void app_input_policy_handle_button(const button_service_event_t *button);

#ifdef __cplusplus
}
#endif
