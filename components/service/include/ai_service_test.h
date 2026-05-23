#pragma once

#ifdef AI_SERVICE_TEST_HOOKS

#include <stddef.h>
#include <stdint.h>

#include "ai_service.h"
#include "audio_service.h"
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

void ai_service_test_reset_runtime(void);
void ai_service_test_prepare_active_turn(const char *session_id, const char *turn_id);
void ai_service_test_attach_client(ws_client_t *client);
esp_err_t ai_service_test_apply_cloud_result(const ws_client_result_t *result);
void ai_service_test_trigger_recv_watchdog(void);
void ai_service_test_get_playback_stats(ai_service_test_playback_stats_t *out);

#ifdef __cplusplus
}
#endif

#endif
