#include "app_home_event.h"

#include "app_home_page.h"

void app_ui_page_home_reset_refs(void)
{
    app_home_page_reset_refs();
}

void app_ui_page_home_render(lv_obj_t *parent, const app_home_model_t *model)
{
    app_home_page_render(parent, model);
}
