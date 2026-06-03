#pragma once

#include <stdbool.h>

#include "app_view_models.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    APP_AI_RUNTIME_EVENT_WAKE = 0,
    APP_AI_RUNTIME_EVENT_UPDATED,
    APP_AI_RUNTIME_EVENT_ERROR,
    APP_AI_RUNTIME_EVENT_GATEWAY_UPDATED,
} app_ai_runtime_event_t;

typedef void (*app_ai_runtime_event_cb_t)(app_ai_runtime_event_t event, void *ctx);

typedef struct {
    const char *client_id;
    const char *websocket_uri;
    app_ai_runtime_event_cb_t event_cb;
    void *event_ctx;
} app_ai_runtime_config_t;

esp_err_t app_ai_runtime_init(const app_ai_runtime_config_t *config);
esp_err_t app_ai_runtime_activate(void);
esp_err_t app_ai_runtime_start(void);
esp_err_t app_ai_runtime_stop(void);
esp_err_t app_ai_runtime_interrupt_output(void);
esp_err_t app_ai_runtime_probe_gateway_async(void);
app_ai_gateway_status_t app_ai_runtime_get_gateway_status(void);
bool app_ai_runtime_is_active(void);
bool app_ai_runtime_has_active_session(void);
bool app_ai_runtime_poll(void);
void app_ai_runtime_get_ai_model(app_ai_model_t *out);

#ifdef __cplusplus
}
#endif
