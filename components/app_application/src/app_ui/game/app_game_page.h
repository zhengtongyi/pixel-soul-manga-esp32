#pragma once

#include "app_ui_internal.h"

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void app_game_page_render(lv_obj_t *parent);
void app_game_page_reset_refs(void);
bool app_game_page_add_merit(uint16_t *out_merit_count);

#ifdef __cplusplus
}
#endif
