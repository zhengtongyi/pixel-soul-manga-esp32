#include "app_nav_flow.h"

#include "app_game_flow.h"
#include "app_page_manager.h"
#include "app_types.h"

void app_nav_flow_next_page(void)
{
    app_page_manager_next_page();
}

void app_nav_flow_go_home(void)
{
    app_page_manager_go_home();
}

void app_nav_flow_refresh_data_bound_page(void)
{
    /* 只有依赖实时数据的页面收到快照更新后需要重绘。 */
    app_page_t page = app_page_manager_get_current_page();

    if (page == APP_PAGE_HOME || page == APP_PAGE_INFO) {
        app_page_manager_refresh();
    }
}

void app_nav_flow_handle_key_button(button_action_t action)
{
    app_game_flow_handle_key_button(action);
}
