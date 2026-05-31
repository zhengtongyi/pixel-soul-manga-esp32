#pragma once

#include "app_view_models.h"
#include "network_service.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    app_status_model_t status;
    app_home_model_t home;
    app_info_model_t info;
} app_model_snapshot_t;

bool app_model_network_ready(const network_snapshot_t *net);

void app_model_build_from_services_with_ai(const app_ai_model_t *ai, app_model_snapshot_t *out);
void app_model_build_from_services(app_model_snapshot_t *out);

#ifdef __cplusplus
}
#endif
