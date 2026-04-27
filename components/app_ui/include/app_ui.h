#pragma once

#include "app_types.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t app_ui_init(void);
void app_ui_show_page(app_page_t page);
void app_ui_game_add_merit(void);

#ifdef __cplusplus
}
#endif
