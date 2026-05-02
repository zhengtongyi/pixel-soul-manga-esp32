#include "app_game_event.h"

#include "display_service.h"
#include "app_game_page.h"
#include "display_config.h"
#include "esp_log.h"

#include <stdint.h>

static const char *TAG = "ui_game";

void app_ui_page_game_reset_refs(void)
{
    app_game_page_reset_refs();
}

void app_ui_page_game_render(lv_obj_t *parent)
{
    app_game_page_render(parent);
}

void app_ui_page_game_add_merit(void)
{
    if (!display_lock(DISPLAY_LOCK_TIMEOUT_MS)) {
        ESP_LOGE(TAG, "game merit skipped: LVGL lock timeout");
        return;
    }

    uint16_t merit_count = 0;
    if (app_game_page_add_merit(&merit_count)) {
        ESP_LOGI(TAG, "merit=%u", merit_count);
    }

    display_unlock();
}
