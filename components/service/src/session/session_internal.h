#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "session.h"

#if !defined(ESP_PLATFORM) && !defined(SESSION_HOST_TEST)
#define SESSION_ADAPTER_OPTIONAL __attribute__((weak))
#else
#define SESSION_ADAPTER_OPTIONAL
#endif

esp_err_t session_adapter_start_transport(const session_config_t *config);
esp_err_t session_adapter_send_json(const char *json, size_t len);
esp_err_t session_adapter_set_voice_activity_enabled(bool enabled) SESSION_ADAPTER_OPTIONAL;
esp_err_t session_adapter_set_audio_publish_enabled(bool enabled);
esp_err_t session_adapter_publish_voice_prefix(void) SESSION_ADAPTER_OPTIONAL;
esp_err_t session_adapter_clear_uplink(void) SESSION_ADAPTER_OPTIONAL;
esp_err_t session_adapter_poll_websocket_rx(session_ws_rx_item_t *out, uint32_t timeout_ms);
esp_err_t session_adapter_close_transport(void);
esp_err_t session_adapter_set_downlink_enabled(bool enabled) SESSION_ADAPTER_OPTIONAL;
esp_err_t session_adapter_clear_downlink(void);
esp_err_t session_adapter_interrupt_downlink(void) SESSION_ADAPTER_OPTIONAL;
esp_err_t session_adapter_stop_downlink(void);
esp_err_t session_adapter_set_output_ducking(bool enabled) SESSION_ADAPTER_OPTIONAL;
esp_err_t session_adapter_get_output_snapshot(session_output_snapshot_t *out) SESSION_ADAPTER_OPTIONAL;

#undef SESSION_ADAPTER_OPTIONAL
