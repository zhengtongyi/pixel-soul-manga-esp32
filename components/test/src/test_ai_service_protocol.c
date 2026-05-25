#include "test.h"

#if TEST_AI_SERVICE_PROTOCOL_ENABLED

#include <string.h>

#include "ai_service_test.h"
#include "esp_err.h"
#include "esp_log.h"

static const char *TAG = "test_ai_service_protocol";

static bool expect_true(const char *label, bool ok)
{
    if (ok) {
        ESP_LOGW(TAG, "%s: PASS", label);
        return true;
    }
    ESP_LOGE(TAG, "%s: FAIL", label);
    return false;
}

static void copy_text(char *dst, size_t dst_size, const char *src)
{
    if (dst == NULL || dst_size == 0 || src == NULL) {
        return;
    }

    size_t len = strlen(src);
    if (len >= dst_size) {
        len = dst_size - 1;
    }
    memcpy(dst, src, len);
    dst[len] = '\0';
}

static ws_client_result_t make_event(const char *event,
                                     const char *session_id,
                                     const char *turn_id,
                                     const char *text,
                                     const char *reason)
{
    ws_client_result_t result = {
        .type = WS_CLIENT_RESULT_EVENT,
        .error = ESP_OK,
    };

    if (event != NULL) {
        copy_text(result.event, sizeof(result.event), event);
    }
    if (session_id != NULL) {
        copy_text(result.session_id, sizeof(result.session_id), session_id);
    }
    if (turn_id != NULL) {
        copy_text(result.turn_id, sizeof(result.turn_id), turn_id);
    }
    if (text != NULL) {
        copy_text(result.text, sizeof(result.text), text);
    }
    if (reason != NULL) {
        copy_text(result.reason, sizeof(result.reason), reason);
    }
    return result;
}

static ws_client_result_t make_cloud_error(const char *code,
                                           const char *message,
                                           const char *session_id,
                                           const char *turn_id)
{
    ws_client_result_t result = {
        .type = WS_CLIENT_RESULT_CLOUD_ERROR,
        .error = ESP_OK,
    };

    if (code != NULL) {
        copy_text(result.code, sizeof(result.code), code);
    }
    if (message != NULL) {
        copy_text(result.message, sizeof(result.message), message);
    }
    if (session_id != NULL) {
        copy_text(result.session_id, sizeof(result.session_id), session_id);
    }
    if (turn_id != NULL) {
        copy_text(result.turn_id, sizeof(result.turn_id), turn_id);
    }
    return result;
}

static ws_client_result_t make_stream_data(const uint8_t *pcm, size_t pcm_len)
{
    ws_client_result_t result = {
        .type = WS_CLIENT_RESULT_STREAM_DATA,
        .error = ESP_OK,
        .pcm = pcm,
        .pcm_len = pcm_len,
        .bytes_len = pcm_len,
    };

    cloud_protocol_default_audio_config(&result.audio_config);
    result.audio_config.sample_rate = 16000;
    result.audio_config.channels = 1;
    result.audio_config.bits_per_sample = 16;
    return result;
}

static bool test_reply_text_does_not_start_playback(void)
{
    ai_service_snapshot_t snap;
    ai_service_test_playback_stats_t stats;

    ai_service_test_reset_runtime();
    ai_service_test_prepare_active_turn("sess_test", "turn_test");

    ws_client_result_t reply = make_event("reply_text",
                                          "sess_test",
                                          "turn_test",
                                          "cloud reply",
                                          NULL);
    (void)ai_service_test_apply_cloud_result(&reply);
    ai_service_get_snapshot(&snap);
    ai_service_test_get_playback_stats(&stats);

    bool ok = true;
    ok = expect_true("TEST_AI_SERVICE_PROTOCOL_REPLY_STATE",
                     snap.state == AI_SERVICE_STATE_SPEAKING &&
                     snap.session_open &&
                     strcmp(snap.last_message, "cloud reply") == 0) && ok;
    ok = expect_true("TEST_AI_SERVICE_PROTOCOL_REPLY_NO_PLAYBACK",
                     stats.start_count == 0 &&
                     stats.write_count == 0 &&
                     stats.stop_count == 0) && ok;
    return ok;
}

static bool test_stale_reply_text_is_dropped(void)
{
    ai_service_snapshot_t snap;

    ai_service_test_reset_runtime();
    ai_service_test_prepare_active_turn("sess_test", "turn_test");

    ws_client_result_t reply = make_event("reply_text",
                                          "sess_test",
                                          "turn_old",
                                          "stale reply",
                                          NULL);
    (void)ai_service_test_apply_cloud_result(&reply);
    ai_service_get_snapshot(&snap);

    return expect_true("TEST_AI_SERVICE_PROTOCOL_STALE_REPLY",
                       snap.state == AI_SERVICE_STATE_LISTENING &&
                       strcmp(snap.last_message, "Listening...") == 0);
}

static bool test_continuous_stream_starts_once_and_stops_on_turn_done(void)
{
    static const uint8_t first_pcm[] = {0x01, 0x02, 0x03};
    static const uint8_t second_pcm[] = {0x04, 0x05};
    ai_service_snapshot_t snap;
    ai_service_test_playback_stats_t stats;

    ai_service_test_reset_runtime();
    ai_service_test_prepare_active_turn("sess_test", "turn_test");

    ws_client_result_t first = make_stream_data(first_pcm, sizeof(first_pcm));
    ws_client_result_t second = make_stream_data(second_pcm, sizeof(second_pcm));
    ws_client_result_t done = make_event("turn_done", "sess_test", "turn_test", NULL, NULL);

    (void)ai_service_test_apply_cloud_result(&first);
    (void)ai_service_test_apply_cloud_result(&second);
    ai_service_test_get_playback_stats(&stats);

    bool ok = true;
    ok = expect_true("TEST_AI_SERVICE_PROTOCOL_STREAM_ONCE",
                     stats.start_count == 1 &&
                     stats.write_count == 2 &&
                     stats.written_bytes == sizeof(first_pcm) + sizeof(second_pcm) &&
                     stats.stop_count == 0) && ok;

    (void)ai_service_test_apply_cloud_result(&done);
    ai_service_get_snapshot(&snap);
    ai_service_test_get_playback_stats(&stats);
    ok = expect_true("TEST_AI_SERVICE_PROTOCOL_STREAM_DONE_STOP",
                     stats.stop_count == 1 &&
                     snap.state == AI_SERVICE_STATE_LISTENING &&
                     snap.session_open) && ok;
    return ok;
}

static bool test_stream_data_without_session_is_ignored(void)
{
    static const uint8_t pcm[] = {0x01, 0x02};
    ai_service_test_playback_stats_t stats;

    ai_service_test_reset_runtime();
    ws_client_result_t data = make_stream_data(pcm, sizeof(pcm));
    (void)ai_service_test_apply_cloud_result(&data);
    ai_service_test_get_playback_stats(&stats);

    return expect_true("TEST_AI_SERVICE_PROTOCOL_STREAM_NO_SESSION",
                       stats.start_count == 0 &&
                       stats.write_count == 0 &&
                       stats.stop_count == 0);
}

static bool test_turn_cancelled_stops_playback_and_clears_turn(void)
{
    static const uint8_t pcm[] = {0x01, 0x02};
    ai_service_snapshot_t snap;
    ai_service_test_playback_stats_t stats;

    ai_service_test_reset_runtime();
    ai_service_test_prepare_active_turn("sess_test", "turn_test");

    ws_client_result_t data = make_stream_data(pcm, sizeof(pcm));
    ws_client_result_t cancel = make_event("turn_cancelled",
                                           "sess_test",
                                           "turn_test",
                                           NULL,
                                           "stop_text");
    (void)ai_service_test_apply_cloud_result(&data);
    (void)ai_service_test_apply_cloud_result(&cancel);
    ai_service_get_snapshot(&snap);
    ai_service_test_get_playback_stats(&stats);

    return expect_true("TEST_AI_SERVICE_PROTOCOL_CANCEL_STOP",
                       stats.stop_count == 1 &&
                       snap.state == AI_SERVICE_STATE_LISTENING &&
                       snap.session_open &&
                       snap.turn_id[0] == '\0');
}

static bool test_provider_error_keeps_session_listening(void)
{
    ai_service_snapshot_t snap;

    ai_service_test_reset_runtime();
    ai_service_test_prepare_active_turn("sess_test", "turn_test");

    ws_client_result_t error = make_cloud_error("agent_failed",
                                                "Agent failed",
                                                "sess_test",
                                                "turn_test");
    esp_err_t ret = ai_service_test_apply_cloud_result(&error);
    ai_service_get_snapshot(&snap);

    bool ok = true;
    ok = expect_true("TEST_AI_SERVICE_PROTOCOL_PROVIDER_ERROR_RET",
                     ret == ESP_OK) && ok;
    ok = expect_true("TEST_AI_SERVICE_PROTOCOL_PROVIDER_ERROR_SESSION",
                     snap.session_open &&
                     snap.state == AI_SERVICE_STATE_LISTENING &&
                     snap.turn_id[0] == '\0') && ok;
    ok = expect_true("TEST_AI_SERVICE_PROTOCOL_PROVIDER_ERROR_MESSAGE",
                     strcmp(snap.last_message, "AI Error") != 0) && ok;
    return ok;
}

static bool test_disconnect_and_watchdog_stop_playback(void)
{
    static const uint8_t pcm[] = {0x01, 0x02};
    ai_service_snapshot_t snap;
    ai_service_test_playback_stats_t stats;
    bool ok = true;

    ai_service_test_reset_runtime();
    ai_service_test_prepare_active_turn("sess_test", "turn_test");
    ws_client_result_t data = make_stream_data(pcm, sizeof(pcm));
    ws_client_result_t disconnect = {
        .type = WS_CLIENT_RESULT_DISCONNECT,
        .error = ESP_OK,
    };
    copy_text(disconnect.session_id, sizeof(disconnect.session_id), "sess_test");
    copy_text(disconnect.reason, sizeof(disconnect.reason), "audio_stream_idle_timeout");

    (void)ai_service_test_apply_cloud_result(&data);
    (void)ai_service_test_apply_cloud_result(&disconnect);
    ai_service_get_snapshot(&snap);
    ai_service_test_get_playback_stats(&stats);
    ok = expect_true("TEST_AI_SERVICE_PROTOCOL_DISCONNECT_STOP",
                     stats.stop_count == 1 &&
                     snap.state == AI_SERVICE_STATE_IDLE &&
                     !snap.session_open) && ok;

    ai_service_test_reset_runtime();
    ai_service_test_prepare_active_turn("sess_test", "turn_test");
    ws_client_config_t config;
    ws_client_t *client = NULL;
    ws_client_config_init_defaults(&config);
    config.uri = "ws://test.local";
    config.device_id = "device_protocol";
    config.send_json_buffer_size = 256;
    config.recv_json_buffer_size = 256;
    config.pcm_buffer_size = 64;
    ok = expect_true("TEST_AI_SERVICE_PROTOCOL_WATCHDOG_CLIENT_CREATE",
                     ws_client_create(&client, &config) == ESP_OK) && ok;
    ai_service_test_attach_client(client);
    data = make_stream_data(pcm, sizeof(pcm));
    (void)ai_service_test_apply_cloud_result(&data);
    ai_service_test_trigger_recv_watchdog();
    ai_service_get_snapshot(&snap);
    ai_service_test_get_playback_stats(&stats);
    ok = expect_true("TEST_AI_SERVICE_PROTOCOL_WATCHDOG_STOP",
                     stats.stop_count == 1 &&
                     snap.state == AI_SERVICE_STATE_IDLE &&
                     !snap.session_open) && ok;
    return ok;
}

static bool test_wake_warmup_timeout_is_longer_than_recv_watchdog(void)
{
    bool ok = true;

    ok = expect_true("TEST_AI_SERVICE_PROTOCOL_RECV_WATCHDOG_DEFAULT",
                     AI_SERVICE_DEFAULT_RECV_WATCHDOG_TIMEOUT_MS == 15000U) && ok;
    ok = expect_true("TEST_AI_SERVICE_PROTOCOL_WAKE_WARMUP_TIMEOUT",
                     AI_SERVICE_WAKE_WARMUP_TIMEOUT_MS == 45000U) && ok;
    ok = expect_true("TEST_AI_SERVICE_PROTOCOL_WAKE_WARMUP_LIMIT",
                     AI_SERVICE_WAKE_WARMUP_TIMEOUT_MS <= AI_SERVICE_MAX_RECV_WATCHDOG_TIMEOUT_MS) && ok;
    return ok;
}

void test_run_ai_service_protocol(void)
{
    ESP_LOGW(TAG, "TEST_AI_SERVICE_PROTOCOL: START");

    bool ok = true;
    ok = test_reply_text_does_not_start_playback() && ok;
    ok = test_stale_reply_text_is_dropped() && ok;
    ok = test_continuous_stream_starts_once_and_stops_on_turn_done() && ok;
    ok = test_stream_data_without_session_is_ignored() && ok;
    ok = test_turn_cancelled_stops_playback_and_clears_turn() && ok;
    ok = test_provider_error_keeps_session_listening() && ok;
    ok = test_disconnect_and_watchdog_stop_playback() && ok;
    ok = test_wake_warmup_timeout_is_longer_than_recv_watchdog() && ok;

    if (ok) {
        ESP_LOGW(TAG, "TEST_AI_SERVICE_PROTOCOL: PASS");
    } else {
        ESP_LOGE(TAG, "TEST_AI_SERVICE_PROTOCOL: FAIL");
    }
}

#endif
