#include "app_game_event.h"

#include "app_game_page.h"
#include "display_config.h"
#include "display_service.h"
#include "esp_log.h"

static const char *TAG = "ui_game";

void app_ui_page_game_reset_refs(void)
{
    app_game_page_reset_refs();
}

void app_ui_page_game_render(lv_obj_t *parent, const app_game_model_t *model)
{
    app_game_page_render(parent, model);
}

void app_ui_page_game_update_model(const app_game_model_t *model)
{
    if (!display_lock(DISPLAY_LOCK_TIMEOUT_MS)) {
        ESP_LOGE(TAG, "game model skipped: LVGL lock timeout");
        return;
    }

    app_game_page_update_model(model);

    display_unlock();
}

void app_ui_page_game_show_hit_feedback(void)
{
    if (!display_lock(DISPLAY_LOCK_TIMEOUT_MS)) {
        ESP_LOGE(TAG, "game hit skipped: LVGL lock timeout");
        return;
    }

    (void)app_game_page_show_hit_feedback();

    display_unlock();
}
