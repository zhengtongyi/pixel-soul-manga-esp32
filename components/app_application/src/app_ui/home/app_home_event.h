#pragma once

#include "app_ui_internal.h"
#include "app_view_models.h"

#ifdef __cplusplus
extern "C" {
#endif

void app_ui_page_home_render(lv_obj_t *parent, const app_home_model_t *model);
void app_ui_page_home_reset_refs(void);

#ifdef __cplusplus
}
#endif
