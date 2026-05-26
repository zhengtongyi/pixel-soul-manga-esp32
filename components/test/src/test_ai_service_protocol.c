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

static ws_client_result_t make_turn_new(const char *session_id,
                                        const char *turn_id,
                                        const char *text)
{
    ws_client_result_t result = {
        .type = WS_CLIENT_RESULT_TURN_NEW,
        .error = ESP_OK,
    };

    copy_text(result.session_id, sizeof(result.session_id), session_id);
    copy_text(result.turn_id, sizeof(result.turn_id), turn_id);
    copy_text(result.text, sizeof(result.text), text);
    return result;
}

static ws_client_result_t make_output_text(const char *session_id,
                                           const char *turn_id,
                                           const char *text)
{
    ws_client_result_t result = {
        .type = WS_CLIENT_RESULT_OUTPUT_TEXT,
        .error = ESP_OK,
    };

    copy_text(result.session_id, sizeof(result.session_id), session_id);
    copy_text(result.turn_id, sizeof(result.turn_id), turn_id);
    copy_text(result.text, sizeof(result.text), text);
    return result;
}

static ws_client_result_t make_turn_done(const char *session_id, const char *turn_id)
{
    ws_client_result_t result = {
        .type = WS_CLIENT_RESULT_TURN_DONE,
        .error = ESP_OK,
    };

    copy_text(result.session_id, sizeof(result.session_id), session_id);
    copy_text(result.turn_id, sizeof(result.turn_id), turn_id);
    return result;
}

static ws_client_result_t make_session_close(const char *session_id, const char *reason)
{
    ws_client_result_t result = {
        .type = WS_CLIENT_RESULT_SESSION_CLOSE,
        .error = ESP_OK,
    };

    copy_text(result.session_id, sizeof(result.session_id), session_id);
    copy_text(result.reason, sizeof(result.reason), reason);
    return result;
}

static ws_client_result_t make_cloud_error(const char *code,
                                           const char *message,
                                           const char *scope,
                                           bool retryable,
                                           const char *session_id,
                                           const char *turn_id)
{
    ws_client_result_t result = {
        .type = WS_CLIENT_RESULT_CLOUD_ERROR,
        .error = ESP_OK,
        .retryable = retryable,
    };

    copy_text(result.code, sizeof(result.code), code);
    copy_text(result.message, sizeof(result.message), message);
    copy_text(result.scope, sizeof(result.scope), scope);
    copy_text(result.session_id, sizeof(result.session_id), session_id);
    copy_text(result.turn_id, sizeof(result.turn_id), turn_id);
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

static bool test_wake_start_success_opens_input_audio_gate(void)
{
    ai_service_test_cloud_stats_t stats;
    bool gate_open = false;

    ai_service_test_reset_runtime();
    ai_service_test_prepare_open_session("sess_test");

    ai_service_test_handle_sr_event(SR_SERVICE_EVENT_WAKE_WORD);
    ai_service_test_get_input_gate(&gate_open);
    ai_service_test_get_cloud_stats(&stats);

    bool ok = true;
    ok = expect_true("TEST_AI_SERVICE_PROTOCOL_WAKE_SENT",
                     stats.wake_start_count == 1 &&
                     strcmp(stats.last_wake_session_id, "sess_test") == 0) && ok;
    ok = expect_true("TEST_AI_SERVICE_PROTOCOL_WAKE_GATE_OPEN",
                     gate_open && stats.gate_is_open && stats.gate_open_count == 1) && ok;
    return ok;
}

static bool test_wake_start_failure_does_not_open_gate(void)
{
    ai_service_snapshot_t snap;
    ai_service_test_cloud_stats_t stats;
    bool gate_open = true;

    ai_service_test_reset_runtime();
    ai_service_test_prepare_open_session("sess_test");
    ai_service_test_set_wake_start_result(ESP_FAIL);

    ai_service_test_handle_sr_event(SR_SERVICE_EVENT_WAKE_WORD);
    ai_service_test_get_input_gate(&gate_open);
    ai_service_test_get_cloud_stats(&stats);
    ai_service_get_snapshot(&snap);

    bool ok = true;
    ok = expect_true("TEST_AI_SERVICE_PROTOCOL_WAKE_FAIL_SENT",
                     stats.wake_start_count == 1) && ok;
    ok = expect_true("TEST_AI_SERVICE_PROTOCOL_WAKE_FAIL_GATE_CLOSED",
                     !gate_open && !stats.gate_is_open) && ok;
    ok = expect_true("TEST_AI_SERVICE_PROTOCOL_WAKE_FAIL_ERROR",
                     snap.state == AI_SERVICE_STATE_ERROR &&
                     !snap.session_open) && ok;
    return ok;
}

static bool test_stream_reset_failure_closes_session(void)
{
    ai_service_snapshot_t snap;
    ai_service_test_cloud_stats_t stats;
    bool gate_open = true;

    ai_service_test_reset_runtime();
    ai_service_test_prepare_open_session("sess_test");
    ai_service_test_set_stream_reset_result(ESP_FAIL);

    ai_service_test_handle_sr_event(SR_SERVICE_EVENT_WAKE_WORD);
    ai_service_test_get_input_gate(&gate_open);
    ai_service_test_get_cloud_stats(&stats);
    ai_service_get_snapshot(&snap);

    bool ok = true;
    ok = expect_true("TEST_AI_SERVICE_PROTOCOL_RESET_FAIL_WAKE_SENT",
                     stats.wake_start_count == 1) && ok;
    ok = expect_true("TEST_AI_SERVICE_PROTOCOL_RESET_FAIL_GATE_CLOSED",
                     !gate_open && !stats.gate_is_open) && ok;
    ok = expect_true("TEST_AI_SERVICE_PROTOCOL_RESET_FAIL_CLOSE_REASON",
                     stats.session_close_count == 1 &&
                     strcmp(stats.last_close_reason, "client_internal_error") == 0) && ok;
    ok = expect_true("TEST_AI_SERVICE_PROTOCOL_RESET_FAIL_ERROR",
                     snap.state == AI_SERVICE_STATE_ERROR &&
                     !snap.session_open) && ok;
    return ok;
}

static bool test_output_context_lifecycle(void)
{
    static const uint8_t first_pcm[] = {0x01, 0x02, 0x03};
    static const uint8_t second_pcm[] = {0x04, 0x05};
    ai_service_snapshot_t snap;
    ai_service_test_playback_stats_t playback;
    bool gate_open = false;

    ai_service_test_reset_runtime();
    ai_service_test_prepare_open_session("sess_test");
    ai_service_test_set_input_gate(true);

    ws_client_result_t turn = make_turn_new("sess_test", "turn_1", "input text");
    ws_client_result_t text = make_output_text("sess_test", "turn_1", "cloud reply");
    ws_client_result_t first = make_stream_data(first_pcm, sizeof(first_pcm));
    ws_client_result_t second = make_stream_data(second_pcm, sizeof(second_pcm));
    ws_client_result_t done = make_turn_done("sess_test", "turn_1");

    (void)ai_service_test_apply_cloud_result(&turn);
    ai_service_get_snapshot(&snap);

    bool ok = true;
    ok = expect_true("TEST_AI_SERVICE_PROTOCOL_TURN_NEW",
                     snap.state == AI_SERVICE_STATE_THINKING &&
                     snap.session_open &&
                     strcmp(snap.turn_id, "turn_1") == 0) && ok;

    (void)ai_service_test_apply_cloud_result(&text);
    ai_service_get_snapshot(&snap);
    ok = expect_true("TEST_AI_SERVICE_PROTOCOL_OUTPUT_TEXT",
                     snap.state == AI_SERVICE_STATE_THINKING &&
                     strcmp(snap.last_message, "cloud reply") == 0) && ok;

    (void)ai_service_test_apply_cloud_result(&first);
    (void)ai_service_test_apply_cloud_result(&second);
    ai_service_get_snapshot(&snap);
    ai_service_test_get_playback_stats(&playback);
    ok = expect_true("TEST_AI_SERVICE_PROTOCOL_BINARY_PLAYBACK",
                     snap.state == AI_SERVICE_STATE_SPEAKING &&
                     strcmp(snap.last_message, "cloud reply") == 0 &&
                     playback.start_count == 1 &&
                     playback.write_count == 2 &&
                     playback.written_bytes == sizeof(first_pcm) + sizeof(second_pcm)) && ok;

    (void)ai_service_test_apply_cloud_result(&done);
    ai_service_get_snapshot(&snap);
    ai_service_test_get_playback_stats(&playback);
    ai_service_test_get_input_gate(&gate_open);
    ok = expect_true("TEST_AI_SERVICE_PROTOCOL_TURN_DONE_KEEP_SESSION_GATE",
                     playback.stop_count == 1 &&
                     snap.state == AI_SERVICE_STATE_LISTENING &&
                     snap.session_open &&
                     snap.turn_id[0] == '\0' &&
                     gate_open) && ok;
    return ok;
}

static bool test_turn_new_replaces_old_output_context(void)
{
    static const uint8_t pcm[] = {0x01, 0x02};
    ai_service_snapshot_t snap;
    ai_service_test_playback_stats_t playback;

    ai_service_test_reset_runtime();
    ai_service_test_prepare_open_session("sess_test");

    ws_client_result_t turn1 = make_turn_new("sess_test", "turn_1", NULL);
    ws_client_result_t data = make_stream_data(pcm, sizeof(pcm));
    ws_client_result_t turn2 = make_turn_new("sess_test", "turn_2", NULL);
    ws_client_result_t stale_text = make_output_text("sess_test", "turn_1", "stale");
    ws_client_result_t fresh_text = make_output_text("sess_test", "turn_2", "fresh");

    (void)ai_service_test_apply_cloud_result(&turn1);
    (void)ai_service_test_apply_cloud_result(&data);
    (void)ai_service_test_apply_cloud_result(&turn2);
    (void)ai_service_test_apply_cloud_result(&stale_text);
    (void)ai_service_test_apply_cloud_result(&fresh_text);

    ai_service_get_snapshot(&snap);
    ai_service_test_get_playback_stats(&playback);

    return expect_true("TEST_AI_SERVICE_PROTOCOL_TURN_REPLACE",
                       playback.stop_count == 1 &&
                       strcmp(snap.turn_id, "turn_2") == 0 &&
                       strcmp(snap.last_message, "fresh") == 0);
}

static bool test_stream_data_without_turn_is_ignored(void)
{
    static const uint8_t pcm[] = {0x01, 0x02};
    ai_service_test_playback_stats_t playback;

    ai_service_test_reset_runtime();
    ai_service_test_prepare_open_session("sess_test");

    ws_client_result_t data = make_stream_data(pcm, sizeof(pcm));
    (void)ai_service_test_apply_cloud_result(&data);
    ai_service_test_get_playback_stats(&playback);

    return expect_true("TEST_AI_SERVICE_PROTOCOL_STREAM_NO_TURN",
                       playback.start_count == 0 &&
                       playback.write_count == 0 &&
                       playback.stop_count == 0);
}

static bool test_server_busy_keeps_session_and_gate(void)
{
    ai_service_snapshot_t snap;
    ai_service_test_cloud_stats_t stats;
    bool gate_open = false;

    ai_service_test_reset_runtime();
    ai_service_test_prepare_open_session("sess_test");
    ai_service_test_set_input_gate(true);

    ws_client_result_t busy = make_cloud_error("server_busy",
                                               "Server busy",
                                               "session",
                                               true,
                                               "sess_test",
                                               NULL);
    esp_err_t ret = ai_service_test_apply_cloud_result(&busy);
    ai_service_get_snapshot(&snap);
    ai_service_test_get_input_gate(&gate_open);
    ai_service_test_get_cloud_stats(&stats);

    bool ok = true;
    ok = expect_true("TEST_AI_SERVICE_PROTOCOL_BUSY_RET", ret == ESP_OK) && ok;
    ok = expect_true("TEST_AI_SERVICE_PROTOCOL_BUSY_SESSION_GATE",
                     snap.session_open &&
                     snap.state == AI_SERVICE_STATE_LISTENING &&
                     gate_open &&
                     stats.session_close_count == 0) && ok;
    return ok;
}

static bool test_wrong_session_server_busy_keeps_current_session(void)
{
    static const uint8_t pcm[] = {0x01, 0x02};
    ai_service_snapshot_t snap;
    ai_service_test_playback_stats_t playback;
    ai_service_test_cloud_stats_t stats;
    bool gate_open = false;

    ai_service_test_reset_runtime();
    ai_service_test_prepare_active_turn("sess_test", "turn_1");
    ai_service_test_set_input_gate(true);

    ws_client_result_t data = make_stream_data(pcm, sizeof(pcm));
    ws_client_result_t busy = make_cloud_error("server_busy",
                                               "Server busy",
                                               "session",
                                               true,
                                               "other_session",
                                               NULL);

    (void)ai_service_test_apply_cloud_result(&data);
    esp_err_t ret = ai_service_test_apply_cloud_result(&busy);
    ai_service_get_snapshot(&snap);
    ai_service_test_get_input_gate(&gate_open);
    ai_service_test_get_playback_stats(&playback);
    ai_service_test_get_cloud_stats(&stats);

    bool ok = true;
    ok = expect_true("TEST_AI_SERVICE_PROTOCOL_WRONG_BUSY_RET", ret == ESP_OK) && ok;
    ok = expect_true("TEST_AI_SERVICE_PROTOCOL_WRONG_BUSY_KEEP_ACTIVE",
                     snap.session_open &&
                     strcmp(snap.session_id, "sess_test") == 0 &&
                     strcmp(snap.turn_id, "turn_1") == 0 &&
                     gate_open &&
                     playback.start_count == 1 &&
                     playback.stop_count == 0 &&
                     stats.session_close_count == 0) && ok;
    ok = expect_true("TEST_AI_SERVICE_PROTOCOL_WRONG_BUSY_MISMATCH_SENT",
                     stats.error_send_count == 1 &&
                     strcmp(stats.last_error_code, "session_id_mismatch") == 0 &&
                     strcmp(stats.last_error_scope, "session") == 0 &&
                     strcmp(stats.last_error_session_id, "sess_test") == 0) && ok;
    return ok;
}

static bool test_server_idle_session_close_is_normal_done(void)
{
    static const uint8_t pcm[] = {0x01, 0x02};
    ai_service_snapshot_t snap;
    ai_service_test_playback_stats_t playback;
    bool gate_open = true;

    ai_service_test_reset_runtime();
    ai_service_test_prepare_active_turn("sess_test", "turn_1");
    ai_service_test_set_input_gate(true);
    ws_client_result_t data = make_stream_data(pcm, sizeof(pcm));
    ws_client_result_t close = make_session_close("sess_test", "input_audio_idle_timeout");

    (void)ai_service_test_apply_cloud_result(&data);
    (void)ai_service_test_apply_cloud_result(&close);
    ai_service_get_snapshot(&snap);
    ai_service_test_get_playback_stats(&playback);
    ai_service_test_get_input_gate(&gate_open);

    return expect_true("TEST_AI_SERVICE_PROTOCOL_IDLE_CLOSE_DONE",
                       playback.stop_count == 1 &&
                       snap.state == AI_SERVICE_STATE_IDLE &&
                       snap.last_error == ESP_OK &&
                       !snap.session_open &&
                       !gate_open);
}

static bool assert_mismatched_session_close_keeps_active(const char *label, const char *session_id)
{
    static const uint8_t pcm[] = {0x01, 0x02};
    ai_service_snapshot_t snap;
    ai_service_test_playback_stats_t playback;
    ai_service_test_cloud_stats_t stats;
    bool gate_open = false;

    ai_service_test_reset_runtime();
    ai_service_test_prepare_active_turn("sess_test", "turn_1");
    ai_service_test_set_input_gate(true);

    ws_client_result_t data = make_stream_data(pcm, sizeof(pcm));
    ws_client_result_t close = make_session_close(session_id, "input_audio_idle_timeout");

    (void)ai_service_test_apply_cloud_result(&data);
    esp_err_t ret = ai_service_test_apply_cloud_result(&close);
    ai_service_get_snapshot(&snap);
    ai_service_test_get_playback_stats(&playback);
    ai_service_test_get_cloud_stats(&stats);
    ai_service_test_get_input_gate(&gate_open);

    bool ok = true;
    ok = expect_true(label, ret == ESP_OK) && ok;
    ok = expect_true("TEST_AI_SERVICE_PROTOCOL_MISMATCH_ERROR_SENT",
                     stats.error_send_count == 1 &&
                     strcmp(stats.last_error_code, "session_id_mismatch") == 0 &&
                     strcmp(stats.last_error_scope, "session") == 0 &&
                     strcmp(stats.last_error_session_id, "sess_test") == 0) && ok;
    ok = expect_true("TEST_AI_SERVICE_PROTOCOL_MISMATCH_KEEP_ACTIVE",
                     snap.session_open &&
                     strcmp(snap.session_id, "sess_test") == 0 &&
                     strcmp(snap.turn_id, "turn_1") == 0 &&
                     gate_open &&
                     playback.start_count == 1 &&
                     playback.stop_count == 0 &&
                     stats.session_close_count == 0) && ok;
    return ok;
}

static bool assert_mismatched_session_close_without_reason_keeps_active(const char *label,
                                                                       const char *session_id)
{
    ai_service_snapshot_t snap;
    ai_service_test_cloud_stats_t stats;
    bool gate_open = false;

    ai_service_test_reset_runtime();
    ai_service_test_prepare_open_session("sess_test");
    ai_service_test_set_input_gate(true);

    ws_client_result_t close = make_session_close(session_id, NULL);
    esp_err_t ret = ai_service_test_apply_cloud_result(&close);
    ai_service_get_snapshot(&snap);
    ai_service_test_get_cloud_stats(&stats);
    ai_service_test_get_input_gate(&gate_open);

    bool ok = true;
    ok = expect_true(label, ret == ESP_OK) && ok;
    ok = expect_true("TEST_AI_SERVICE_PROTOCOL_MISMATCH_NO_REASON_ERROR_SENT",
                     stats.error_send_count == 1 &&
                     strcmp(stats.last_error_code, "session_id_mismatch") == 0 &&
                     strcmp(stats.last_error_session_id, "sess_test") == 0) && ok;
    ok = expect_true("TEST_AI_SERVICE_PROTOCOL_MISMATCH_NO_REASON_KEEP_ACTIVE",
                     snap.session_open &&
                     strcmp(snap.session_id, "sess_test") == 0 &&
                     gate_open &&
                     stats.session_close_count == 0) && ok;
    return ok;
}

static bool test_session_close_mismatched_session_id_reports_error_and_keeps_active_session(void)
{
    bool ok = true;
    ok = assert_mismatched_session_close_keeps_active(
             "TEST_AI_SERVICE_PROTOCOL_CLOSE_MISSING_SESSION",
             NULL) && ok;
    ok = assert_mismatched_session_close_keeps_active(
             "TEST_AI_SERVICE_PROTOCOL_CLOSE_EMPTY_SESSION",
             "") && ok;
    ok = assert_mismatched_session_close_keeps_active(
             "TEST_AI_SERVICE_PROTOCOL_CLOSE_WRONG_SESSION",
             "other_session") && ok;
    ok = assert_mismatched_session_close_without_reason_keeps_active(
             "TEST_AI_SERVICE_PROTOCOL_CLOSE_MISSING_SESSION_NO_REASON",
             NULL) && ok;
    ok = assert_mismatched_session_close_without_reason_keeps_active(
             "TEST_AI_SERVICE_PROTOCOL_CLOSE_EMPTY_SESSION_NO_REASON",
             "") && ok;
    ok = assert_mismatched_session_close_without_reason_keeps_active(
             "TEST_AI_SERVICE_PROTOCOL_CLOSE_WRONG_SESSION_NO_REASON",
             "other_session") && ok;
    return ok;
}

static bool test_current_session_malformed_close_is_protocol_error(void)
{
    ai_service_snapshot_t snap;
    ai_service_test_cloud_stats_t stats;
    bool gate_open = true;

    ai_service_test_reset_runtime();
    ai_service_test_prepare_open_session("sess_test");
    ai_service_test_set_input_gate(true);

    ws_client_result_t close = make_session_close("sess_test", NULL);
    esp_err_t ret = ai_service_test_apply_cloud_result(&close);
    ai_service_get_snapshot(&snap);
    ai_service_test_get_cloud_stats(&stats);
    ai_service_test_get_input_gate(&gate_open);

    bool ok = true;
    ok = expect_true("TEST_AI_SERVICE_PROTOCOL_MALFORMED_CLOSE_RET", ret != ESP_OK) && ok;
    ok = expect_true("TEST_AI_SERVICE_PROTOCOL_MALFORMED_CLOSE_STATE",
                     snap.state == AI_SERVICE_STATE_ERROR &&
                     !snap.session_open &&
                     !gate_open) && ok;
    ok = expect_true("TEST_AI_SERVICE_PROTOCOL_MALFORMED_CLOSE_REASON",
                     stats.session_close_count == 1 &&
                     strcmp(stats.last_close_reason, "protocol_error") == 0) && ok;
    return ok;
}

static bool test_server_message_timeout_closes_session(void)
{
    ai_service_snapshot_t snap;
    ai_service_test_cloud_stats_t stats;
    bool gate_open = true;

    ai_service_test_reset_runtime();
    ai_service_test_prepare_open_session("sess_test");
    ai_service_test_set_input_gate(true);

    ai_service_test_trigger_server_message_timeout();
    ai_service_get_snapshot(&snap);
    ai_service_test_get_cloud_stats(&stats);
    ai_service_test_get_input_gate(&gate_open);

    bool ok = true;
    ok = expect_true("TEST_AI_SERVICE_PROTOCOL_MESSAGE_TIMEOUT_CLOSE",
                     stats.session_close_count == 1 &&
                     strcmp(stats.last_close_reason, "server_message_timeout") == 0) && ok;
    ok = expect_true("TEST_AI_SERVICE_PROTOCOL_MESSAGE_TIMEOUT_STATE",
                     snap.state == AI_SERVICE_STATE_IDLE &&
                     !snap.session_open &&
                     !gate_open) && ok;
    return ok;
}

static bool test_timeout_constants(void)
{
    return expect_true("TEST_AI_SERVICE_PROTOCOL_SERVER_MESSAGE_TIMEOUT_DEFAULT",
                       AI_SERVICE_DEFAULT_SERVER_MESSAGE_TIMEOUT_MS == 60000U);
}

void test_run_ai_service_protocol(void)
{
    ESP_LOGW(TAG, "TEST_AI_SERVICE_PROTOCOL: START");

    bool ok = true;
    ok = test_wake_start_success_opens_input_audio_gate() && ok;
    ok = test_wake_start_failure_does_not_open_gate() && ok;
    ok = test_stream_reset_failure_closes_session() && ok;
    ok = test_output_context_lifecycle() && ok;
    ok = test_turn_new_replaces_old_output_context() && ok;
    ok = test_stream_data_without_turn_is_ignored() && ok;
    ok = test_server_busy_keeps_session_and_gate() && ok;
    ok = test_wrong_session_server_busy_keeps_current_session() && ok;
    ok = test_server_idle_session_close_is_normal_done() && ok;
    ok = test_session_close_mismatched_session_id_reports_error_and_keeps_active_session() && ok;
    ok = test_current_session_malformed_close_is_protocol_error() && ok;
    ok = test_server_message_timeout_closes_session() && ok;
    ok = test_timeout_constants() && ok;

    if (ok) {
        ESP_LOGW(TAG, "TEST_AI_SERVICE_PROTOCOL: PASS");
    } else {
        ESP_LOGE(TAG, "TEST_AI_SERVICE_PROTOCOL: FAIL");
    }
}

#endif
