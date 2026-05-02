#pragma once

#include "app_ui_internal.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const char *wifi_text;
    const char *ip_text;
    const char *ai_text;
    const char *sensor_text;
} app_info_view_model_t;

void app_info_page_render(lv_obj_t *parent, const app_info_view_model_t *view_model);

#ifdef __cplusplus
}
#endif
