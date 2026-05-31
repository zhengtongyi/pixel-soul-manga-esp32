#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "session.h"

esp_err_t session_adapter_start_transport(const session_config_t *config);
esp_err_t session_adapter_send_json(const char *json, size_t len);
esp_err_t session_adapter_enable_streaming(bool enabled);
esp_err_t session_adapter_poll_websocket_rx(session_ws_rx_item_t *out, uint32_t timeout_ms);
esp_err_t session_adapter_close_transport(void);
esp_err_t session_adapter_clear_downlink(void);
esp_err_t session_adapter_stop_downlink(void);
