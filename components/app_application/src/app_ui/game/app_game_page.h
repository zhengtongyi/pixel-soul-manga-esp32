#pragma once

#include "app_ui_internal.h"
#include "app_view_models.h"

#ifdef __cplusplus
extern "C" {
#endif

void app_game_page_render(lv_obj_t *parent, const app_game_model_t *model);
void app_game_page_reset_refs(void);
void app_game_page_update_model(const app_game_model_t *model);
bool app_game_page_show_hit_feedback(void);

#ifdef __cplusplus
}
#endif
