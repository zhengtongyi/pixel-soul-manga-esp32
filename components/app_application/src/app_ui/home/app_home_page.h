#pragma once

#include "app_ui_internal.h"
#include "app_view_models.h"

#ifdef __cplusplus
extern "C" {
#endif

void app_home_page_render(lv_obj_t *parent, const app_home_model_t *view_model);
void app_home_page_reset_refs(void);
void app_home_page_update(const app_home_model_t *view_model);
void app_home_page_update_pet(app_home_pet_slot_t slot);

#ifdef __cplusplus
}
#endif
