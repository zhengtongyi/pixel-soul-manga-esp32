#pragma once

#include "app_types.h"
#include "app_view_models.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t app_ui_init(void);
void app_ui_show_page(app_page_t page);
void app_ui_refresh_status_bar(app_page_t page);
void app_ui_set_status_model(const app_status_model_t *model);
void app_ui_set_home_model(const app_home_model_t *model);
void app_ui_set_info_model(const app_info_model_t *model);
void app_ui_set_game_model(const app_game_model_t *model);
void app_ui_set_footer_model(const app_footer_model_t *model);
void app_ui_game_show_hit_feedback(void);

#ifdef __cplusplus
}
#endif
