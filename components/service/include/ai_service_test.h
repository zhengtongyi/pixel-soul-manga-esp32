#pragma once

#ifdef AI_SERVICE_TEST_HOOKS

#include <stddef.h>
#include <stdint.h>

#include "ai_service.h"
#include "audio_service.h"
#include "sr_service.h"
#include "ws_client.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint32_t start_count;
    uint32_t write_count;
    uint32_t stop_count;
    size_t written_bytes;
    audio_output_config_t last_config;
} ai_service_test_playback_stats_t;

typedef struct {
    uint32_t wake_start_count;
    uint32_t session_close_count;
    uint32_t error_send_count;
    uint32_t binary_send_count;
    uint32_t gate_open_count;
    uint32_t gate_close_count;
    bool gate_is_open;
    char last_wake_session_id[CLOUD_PROTOCOL_ID_MAX_LEN];
    char last_close_reason[CLOUD_PROTOCOL_REASON_MAX_LEN];
    char last_error_code[CLOUD_PROTOCOL_CODE_MAX_LEN];
    char last_error_scope[CLOUD_PROTOCOL_ERROR_SCOPE_MAX_LEN];
    char last_error_session_id[CLOUD_PROTOCOL_ID_MAX_LEN];
} ai_service_test_cloud_stats_t;

void ai_service_test_reset_runtime(void);
void ai_service_test_prepare_open_session(const char *session_id);
void ai_service_test_prepare_active_turn(const char *session_id, const char *turn_id);
void ai_service_test_attach_client(ws_client_t *client);
esp_err_t ai_service_test_apply_cloud_result(const ws_client_result_t *result);
void ai_service_test_handle_sr_event(sr_service_event_t event);
void ai_service_test_trigger_server_message_timeout(void);
void ai_service_test_get_playback_stats(ai_service_test_playback_stats_t *out);
void ai_service_test_get_cloud_stats(ai_service_test_cloud_stats_t *out);
void ai_service_test_get_input_gate(bool *out);
void ai_service_test_set_input_gate(bool open);
void ai_service_test_set_wake_start_result(esp_err_t ret);
void ai_service_test_set_stream_reset_result(esp_err_t ret);
void ai_service_test_set_session_close_result(esp_err_t ret);

#ifdef __cplusplus
}
#endif

#endif
