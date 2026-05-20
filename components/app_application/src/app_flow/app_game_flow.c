#include "app_game_flow.h"

#include "app_page_manager.h"
#include "app_ui.h"
#include "esp_log.h"

#define APP_GAME_MAX_MERIT 999

static const char *TAG = "app_game_flow";
static app_game_model_t s_game_model;

static void publish_game_model(void)
{
    app_ui_set_game_model(&s_game_model);
}

void app_game_flow_init(void)
{
    s_game_model.merit_count = 0;
    publish_game_model();
}

void app_game_flow_handle_key_button(button_action_t action)
{
    if (action != BUTTON_ACTION_SINGLE_CLICK &&
        action != BUTTON_ACTION_LONG_PRESS &&
        action != BUTTON_ACTION_LONG_HOLD) {
        ESP_LOGD(TAG, "ignore key action: %d", action);
        return;
    }

    if (app_page_manager_get_current_page() != APP_PAGE_GAME) {
        ESP_LOGI(TAG, "KEY action reserved for page: %s",
                 app_page_to_str(app_page_manager_get_current_page()));
        return;
    }

    /* Game flow owns score state; UI only renders the published model and hit feedback. */
    if (s_game_model.merit_count < APP_GAME_MAX_MERIT) {
        s_game_model.merit_count++;
    }

    publish_game_model();
    app_ui_game_show_hit_feedback();
    ESP_LOGI(TAG, "merit=%u", (unsigned)s_game_model.merit_count);
}
