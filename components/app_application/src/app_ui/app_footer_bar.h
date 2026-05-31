#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "app_types.h"
#include "app_view_models.h"
#include "esp_err.h"
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t app_footer_bar_create(lv_obj_t *parent);
void app_footer_bar_set_page(app_page_t page);
void app_footer_bar_set_model(const app_footer_model_t *model);
void app_footer_bar_render_model_unlocked(app_page_t page, const app_footer_model_t *model);

#ifdef __cplusplus
}
#endif
