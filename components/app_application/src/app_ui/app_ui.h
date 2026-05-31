#pragma once

#include "app_types.h"
#include "app_view_models.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t app_ui_init(void);
void app_ui_render_frame(app_page_t page,
                         const app_status_model_t *status,
                         const app_home_model_t *home,
                         const app_game_model_t *game,
                         const app_info_model_t *info,
                         const app_footer_model_t *footer);
void app_ui_render_status(app_page_t page, const app_status_model_t *model);
void app_ui_render_page(app_page_t page,
                        const app_home_model_t *home,
                        const app_game_model_t *game,
                        const app_info_model_t *info);
void app_ui_render_footer(app_page_t page, const app_footer_model_t *model);
void app_ui_update_game(const app_game_model_t *model);
void app_ui_show_game_hit_feedback(void);

#ifdef __cplusplus
}
#endif
