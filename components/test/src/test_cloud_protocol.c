#include "test.h"

#if TEST_CLOUD_PROTOCOL_ENABLED

#include <string.h>

#include "cloud_protocol.h"
#include "esp_err.h"
#include "esp_log.h"

static const char *TAG = "test_cloud_protocol";

static bool expect_ok(const char *label, esp_err_t ret)
{
    if (ret == ESP_OK) {
        ESP_LOGW(TAG, "%s: PASS", label);
        return true;
    }
    ESP_LOGE(TAG, "%s: FAIL err=%s", label, esp_err_to_name(ret));
    return false;
}

static bool expect_err(const char *label, esp_err_t ret)
{
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "%s: PASS err=%s", label, esp_err_to_name(ret));
        return true;
    }
    ESP_LOGE(TAG, "%s: FAIL", label);
    return false;
}

void test_run_cloud_protocol(void)
{
    ESP_LOGW(TAG, "TEST_CLOUD_PROTOCOL: START");

    char buf[1024];
    size_t len = 0;
    cloud_audio_stream_config_t input;
    cloud_audio_stream_config_t output;
    cloud_protocol_message_t msg;

    cloud_protocol_default_audio_config(&input);
    cloud_protocol_default_audio_config(&output);
    output.gain_db = 6;

    bool ok = true;
    ok = expect_ok("TEST_CLOUD_PROTOCOL_BUILD_CONNECT",
                   cloud_protocol_build_connect(buf,
                                                sizeof(buf),
                                                "device_test",
                                                &input,
                                                &output,
                                                "trace_connect",
                                                &len)) && ok;
    ok = ok && strstr(buf, "\"type\":\"connect\"") != NULL;
    ok = ok && strstr(buf, "\"input_audio_config\"") != NULL;
    ok = ok && strstr(buf, "\"output_audio_config\"") != NULL;
    ok = ok && strstr(buf, "\"device_id\":\"device_test\"") != NULL;
    ok = ok && strstr(buf, "\"trace_id\":\"trace_connect\"") != NULL;
    ok = ok && strstr(buf, "\"format\":\"pcm_s16le\"") != NULL;
    ok = ok && strstr(buf, "\"sample_rate\":16000") != NULL;
    ok = ok && strstr(buf, "\"channels\":1") != NULL;
    ok = ok && strstr(buf, "\"bits_per_sample\":16") != NULL;
    ok = ok && strstr(buf, "\"gain_db\":6") != NULL;
    ok = ok && strstr(buf, "\"agent_session_key\"") == NULL;

    ok = expect_ok("TEST_CLOUD_PROTOCOL_BUILD_HELLO",
                   cloud_protocol_build_hello(buf,
                                              sizeof(buf),
                                              "sess_test",
                                              true,
                                              "trace_hello",
                                              &len)) && ok;

    ok = expect_ok("TEST_CLOUD_PROTOCOL_BUILD_AUDIO",
                   cloud_protocol_build_audio(buf,
                                              sizeof(buf),
                                              "sess_test",
                                              "turn_test",
                                              &input,
                                              3200,
                                              100,
                                              "trace_audio",
                                              &len)) && ok;
    ok = ok && strstr(buf, "\"purpose\"") == NULL;

    ok = expect_ok("TEST_CLOUD_PROTOCOL_BUILD_AUDIO_CONTROL_PROBE",
                   cloud_protocol_build_audio_with_purpose(buf,
                                                           sizeof(buf),
                                                           "sess_test",
                                                           "probe_test",
                                                           &input,
                                                           1600,
                                                           300,
                                                           CLOUD_PROTOCOL_AUDIO_PURPOSE_CONTROL_PROBE,
                                                           "trace_probe",
                                                           &len)) && ok;
    ok = ok && strstr(buf, "\"purpose\":\"control_probe\"") != NULL;

    ok = expect_ok("TEST_CLOUD_PROTOCOL_BUILD_AUDIO_STREAM_START",
                   cloud_protocol_build_audio_stream_start(buf,
                                                           sizeof(buf),
                                                           "sess_test",
                                                           "turn_stream",
                                                           "stream_test",
                                                           "trace_stream",
                                                           &len)) && ok;
    ok = ok && strstr(buf, "\"type\":\"audio_stream_start\"") != NULL;
    ok = ok && strstr(buf, "\"stream_id\":\"stream_test\"") != NULL;

    ok = expect_ok("TEST_CLOUD_PROTOCOL_BUILD_AUDIO_STREAM_END",
                   cloud_protocol_build_audio_stream_end(buf,
                                                         sizeof(buf),
                                                         "sess_test",
                                                         "stream_test",
                                                         "device_recv_watchdog_timeout",
                                                         &len)) && ok;
    ok = ok && strstr(buf, "\"type\":\"audio_stream_end\"") != NULL;
    ok = ok && strstr(buf, "\"reason\":\"device_recv_watchdog_timeout\"") != NULL;

    ok = expect_ok("TEST_CLOUD_PROTOCOL_BUILD_END_REASON",
                   cloud_protocol_build_end(buf,
                                            sizeof(buf),
                                            "sess_test",
                                            "device_recv_watchdog_timeout",
                                            "trace_end",
                                            &len)) && ok;
    ok = ok && strstr(buf, "\"reason\":\"device_recv_watchdog_timeout\"") != NULL;

    const char *connect_ack =
        "{\"type\":\"connect_ack\",\"device_id\":\"device_test\",\"accepted\":true,"
        "\"input_audio_config\":{\"format\":\"pcm_s16le\",\"sample_rate\":16000,\"channels\":1,\"bits_per_sample\":16,\"gain_db\":0},"
        "\"output_audio_config\":{\"format\":\"pcm_s16le\",\"sample_rate\":16000,\"channels\":1,\"bits_per_sample\":16,\"gain_db\":6}}";
    ok = expect_ok("TEST_CLOUD_PROTOCOL_PARSE_CONNECT_ACK",
                   cloud_protocol_parse_text(connect_ack, strlen(connect_ack), &msg)) && ok;
    ok = ok && msg.type == CLOUD_PROTOCOL_MSG_CONNECT_ACK && msg.accepted;

    const char *asr_final =
        "{\"type\":\"event\",\"event\":\"asr_final\",\"session_id\":\"sess_test\","
        "\"turn_id\":\"turn_stream\",\"stream_id\":\"stream_test\",\"data\":{\"text\":\"hello\"}}";
    ok = expect_ok("TEST_CLOUD_PROTOCOL_PARSE_ASR_FINAL",
                   cloud_protocol_parse_text(asr_final, strlen(asr_final), &msg)) && ok;
    ok = ok && msg.type == CLOUD_PROTOCOL_MSG_EVENT;
    ok = ok && strcmp(msg.event, "asr_final") == 0;
    ok = ok && strcmp(msg.stream_id, "stream_test") == 0;
    ok = ok && strcmp(msg.text, "hello") == 0;

    const char *reply_text =
        "{\"type\":\"event\",\"event\":\"reply_text\",\"session_id\":\"sess_test\","
        "\"turn_id\":\"turn_stream\",\"data\":{\"text\":\"cloud reply\",\"kind\":\"reply\"}}";
    ok = expect_ok("TEST_CLOUD_PROTOCOL_PARSE_REPLY_TEXT",
                   cloud_protocol_parse_text(reply_text, strlen(reply_text), &msg)) && ok;
    ok = ok && msg.type == CLOUD_PROTOCOL_MSG_EVENT;
    ok = ok && strcmp(msg.event, "reply_text") == 0;
    ok = ok && strcmp(msg.turn_id, "turn_stream") == 0;
    ok = ok && strcmp(msg.text, "cloud reply") == 0;

    const char *audio_chunk =
        "{\"type\":\"audio_chunk\",\"session_id\":\"sess_test\",\"turn_id\":\"turn_stream\","
        "\"kind\":\"tts\",\"text\":\"legacy\",\"chunk_index\":1,\"bytes_len\":4}";
    ok = expect_err("TEST_CLOUD_PROTOCOL_REJECT_AUDIO_CHUNK",
                    cloud_protocol_parse_text(audio_chunk, strlen(audio_chunk), &msg)) && ok;

    if (ok) {
        ESP_LOGW(TAG, "TEST_CLOUD_PROTOCOL: PASS");
    } else {
        ESP_LOGE(TAG, "TEST_CLOUD_PROTOCOL: FAIL");
    }
}

#endif
