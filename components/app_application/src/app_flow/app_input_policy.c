#include "app_input_policy.h"

#include "ai_service.h"
#include "app_ai_flow.h"
#include "app_nav_flow.h"
#include "app_page_manager.h"
#include "app_types.h"
#include "esp_log.h"
#include "network_service.h"

static const char *TAG = "app_input_policy";

static void handle_key_button(button_action_t action)
{
    /* KEY 始终回归页面逻辑，避免重新引入 AI 录音/取消路径。 */
    if (action == BUTTON_ACTION_VERY_LONG_PRESS &&
        app_page_manager_get_current_page() == APP_PAGE_INFO) {
        ESP_LOGI(TAG, "Info KEY very long press: reset Wi-Fi and start provisioning");

        esp_err_t ret = network_service_reset_credentials();
        if (ret != ESP_OK) {
            ESP_LOGW(TAG, "reset Wi-Fi credentials failed: %s", esp_err_to_name(ret));
        }

        ret = network_service_start_provisioning();
        if (ret != ESP_OK) {
            ESP_LOGW(TAG, "start provisioning failed: %s", esp_err_to_name(ret));
        }

        return;
    }

    if (action == BUTTON_ACTION_VERY_LONG_PRESS) {
        ESP_LOGD(TAG, "ignore very long key action on page: %s",
                 app_page_to_str(app_page_manager_get_current_page()));
        return;
    }

    app_nav_flow_handle_key_button(action);
}

static void handle_boot_button(button_action_t action)
{
    /* BOOT 只负责页面导航和 AI 会话开关。 */
    switch (action) {
    case BUTTON_ACTION_SINGLE_CLICK:
        app_nav_flow_next_page();
        break;

    case BUTTON_ACTION_DOUBLE_CLICK:
        app_nav_flow_go_home();
        break;

    case BUTTON_ACTION_LONG_PRESS:
    {
        ai_service_snapshot_t snap;

        ai_service_get_snapshot(&snap);
        if (snap.active || snap.state != AI_SERVICE_STATE_IDLE) {
            ESP_LOGI(TAG, "BOOT long press: deactivate AI state=%d active=%d",
                     (int)snap.state,
                     snap.active ? 1 : 0);
            app_ai_flow_deactivate();
            return;
        }

        ESP_LOGI(TAG, "BOOT long press: activate AI");
        app_ai_flow_activate();
        break;
    }

    default:
        ESP_LOGW(TAG, "unhandled BOOT action: %d", action);
        break;
    }
}

void app_input_policy_handle_button(const button_service_event_t *button)
{
    if (button == NULL) {
        return;
    }

    switch (button->id) {
    case BUTTON_ID_BOOT:
        handle_boot_button(button->action);
        break;

    case BUTTON_ID_KEY:
        handle_key_button(button->action);
        break;

    default:
        ESP_LOGW(TAG, "unknown button id: %d", button->id);
        break;
    }
}
