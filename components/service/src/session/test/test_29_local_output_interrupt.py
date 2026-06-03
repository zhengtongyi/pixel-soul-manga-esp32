#!/usr/bin/env python3
"""T29: KEY interrupt sends turn_terminate and stops local playback immediately."""

from __future__ import annotations

import pathlib
import subprocess
import sys
import tempfile
import textwrap


CASE_ID = "T29_LOCAL_OUTPUT_INTERRUPT"
ROOT = pathlib.Path(__file__).resolve().parents[5]
SESSION_C = ROOT / "components" / "service" / "src" / "session" / "session.c"
SESSION_ADAPTERS_C = ROOT / "components" / "service" / "src" / "session" / "session_adapters.c"


def require(condition: bool, reason: str) -> None:
    if not condition:
        raise AssertionError(reason)


def main() -> int:
    result = "FAIL"
    reason = ""
    build_output = ""
    try:
        session_c = SESSION_C.read_text(encoding="utf-8")
        adapters_c = SESSION_ADAPTERS_C.read_text(encoding="utf-8")
        require("session_interrupt_downlink()" in session_c,
                "KEY interrupt must use the interrupt downlink path")
        require("session_clear_uplink()" in session_c,
                "KEY interrupt must clear queued uplink PCM")
        require("session_adapter_interrupt_downlink" in adapters_c,
                "adapter must expose a TTS-safe downlink interrupt path")
        require("session_adapter_clear_uplink" in adapters_c,
                "adapter must expose an SR uplink clear path")
        require("tts_player_resume(s_session_tts_player)" in adapters_c,
                "reopening downlink must restore TTS base volume after ducking")
        require("tts_player_interrupt(s_session_tts_player)" in adapters_c,
                "downlink interrupt must use the fast TTS interrupt path")
        interrupt_api = adapters_c[
            adapters_c.find("esp_err_t session_adapter_interrupt_downlink(void)"):
            adapters_c.find("esp_err_t session_adapter_stop_downlink(void)")
        ]
        require("tts_player_stop" not in interrupt_api and
                "tts_player_destroy" not in interrupt_api and
                "tts_player_create" not in interrupt_api,
                "KEY interrupt path must not block on stop/destroy/recreate")

        with tempfile.TemporaryDirectory(prefix="session_t29_") as tmp_name:
            tmp = pathlib.Path(tmp_name)
            (tmp / "esp_err.h").write_text(
                textwrap.dedent(
                    """
                    #pragma once
                    typedef int esp_err_t;
                    #define ESP_OK 0
                    #define ESP_FAIL -1
                    #define ESP_ERR_INVALID_ARG 0x102
                    #define ESP_ERR_INVALID_STATE 0x103
                    #define ESP_ERR_NOT_SUPPORTED 0x106
                    """
                ),
                encoding="utf-8",
            )
            (tmp / "ringbuf.h").write_text("#pragma once\ntypedef void *ringbuf_handle_t;\n", encoding="utf-8")
            (tmp / "protocol.h").write_text(
                textwrap.dedent(
                    """
                    #pragma once
                    #include <stdbool.h>
                    #include <stddef.h>
                    #include "esp_err.h"
                    #define PROTOCOL_ID_MAX_LEN 64U
                    #define PROTOCOL_JSON_MAX_LEN 1024U
                    #define PROTOCOL_TEXT_MAX_LEN 256U
                    #define PROTOCOL_CODE_MAX_LEN 40U
                    #define PROTOCOL_MESSAGE_MAX_LEN 128U
                    #define PROTOCOL_SCOPE_MAX_LEN 16U
                    typedef enum {
                        PROTOCOL_MSG_UNKNOWN = 0,
                        PROTOCOL_MSG_SESSION_START,
                        PROTOCOL_MSG_SESSION_START_ACK,
                        PROTOCOL_MSG_WAKE_START,
                        PROTOCOL_MSG_TURN_NEW,
                        PROTOCOL_MSG_OUTPUT_TEXT,
                        PROTOCOL_MSG_TURN_DONE,
                        PROTOCOL_MSG_SESSION_CLOSE,
                        PROTOCOL_MSG_ERROR,
                        PROTOCOL_MSG_TURN_TERMINATE,
                        PROTOCOL_MSG_TURN_TERMINATE_ACK,
                    } protocol_msg_type_t;
                    typedef struct {
                        char code[PROTOCOL_CODE_MAX_LEN];
                        char message[PROTOCOL_MESSAGE_MAX_LEN];
                        bool retryable;
                        char scope[PROTOCOL_SCOPE_MAX_LEN];
                    } protocol_error_t;
                    typedef struct {
                        protocol_msg_type_t type;
                        bool accepted;
                        char session_id[PROTOCOL_ID_MAX_LEN];
                        char turn_id[PROTOCOL_ID_MAX_LEN];
                        char trace_id[PROTOCOL_ID_MAX_LEN];
                        char reason[32];
                        char text[PROTOCOL_TEXT_MAX_LEN];
                        protocol_error_t error;
                    } protocol_message_t;
                    esp_err_t protocol_build_session_start(const char *client_id, const char *trace_id, char *out, size_t out_size, size_t *out_len);
                    esp_err_t protocol_build_wake_start(const char *session_id, const char *trace_id, const char *reason, bool cold_start_warmup, char *out, size_t out_size, size_t *out_len);
                    esp_err_t protocol_build_session_close(const char *session_id, const char *trace_id, const char *reason, char *out, size_t out_size, size_t *out_len);
                    esp_err_t protocol_build_error(const protocol_error_t *error, const char *session_id, const char *turn_id, const char *trace_id, char *out, size_t out_size, size_t *out_len);
                    esp_err_t protocol_build_turn_terminate(const char *session_id, const char *turn_id, const char *trace_id, const char *reason, char *out, size_t out_size, size_t *out_len);
                    esp_err_t protocol_parse_text(const char *json, size_t len, protocol_message_t *out, protocol_error_t *error);
                    """
                ),
                encoding="utf-8",
            )
            (tmp / "session_t29.c").write_text(
                textwrap.dedent(
                    r"""
                    #include <stdbool.h>
                    #include <stdio.h>
                    #include <string.h>

                    #include "session.h"

                    static int send_json_calls;
                    static int downlink_clear_calls;
                    static int downlink_disable_calls;
                    static int downlink_enable_calls;
                    static int publish_disable_calls;
                    static int uplink_clear_calls;
                    static int terminate_json_calls;
                    static int update_count;

                    static void on_session_update(void *ctx)
                    {
                        (void)ctx;
                        update_count++;
                    }

                    esp_err_t protocol_build_session_start(const char *client_id, const char *trace_id, char *out, size_t out_size, size_t *out_len)
                    {
                        (void)trace_id;
                        int n = snprintf(out, out_size, "{\"type\":\"session_start\",\"client_id\":\"%s\"}", client_id);
                        *out_len = (size_t)n;
                        return n > 0 && (size_t)n < out_size ? ESP_OK : ESP_FAIL;
                    }

                    esp_err_t protocol_build_wake_start(const char *session_id, const char *trace_id, const char *reason, bool cold_start_warmup, char *out, size_t out_size, size_t *out_len)
                    {
                        (void)trace_id;
                        (void)reason;
                        (void)cold_start_warmup;
                        int n = snprintf(out, out_size, "{\"type\":\"wake_start\",\"session_id\":\"%s\"}", session_id);
                        *out_len = (size_t)n;
                        return n > 0 && (size_t)n < out_size ? ESP_OK : ESP_FAIL;
                    }

                    esp_err_t protocol_build_session_close(const char *session_id, const char *trace_id, const char *reason, char *out, size_t out_size, size_t *out_len)
                    {
                        (void)session_id;
                        (void)trace_id;
                        (void)reason;
                        int n = snprintf(out, out_size, "{}");
                        *out_len = (size_t)n;
                        return ESP_OK;
                    }

                    esp_err_t protocol_build_error(const protocol_error_t *error, const char *session_id, const char *turn_id, const char *trace_id, char *out, size_t out_size, size_t *out_len)
                    {
                        (void)error;
                        (void)session_id;
                        (void)turn_id;
                        (void)trace_id;
                        int n = snprintf(out, out_size, "{}");
                        *out_len = (size_t)n;
                        return ESP_OK;
                    }

                    esp_err_t protocol_build_turn_terminate(const char *session_id, const char *turn_id, const char *trace_id, const char *reason, char *out, size_t out_size, size_t *out_len)
                    {
                        int n = snprintf(out,
                                         out_size,
                                         "{\"type\":\"turn_terminate\",\"session_id\":\"%s\",\"turn_id\":\"%s\",\"trace_id\":\"%s\",\"reason\":\"%s\"}",
                                         session_id,
                                         turn_id,
                                         trace_id,
                                         reason);
                        *out_len = (size_t)n;
                        return n > 0 && (size_t)n < out_size ? ESP_OK : ESP_FAIL;
                    }

                    esp_err_t protocol_parse_text(const char *json, size_t len, protocol_message_t *out, protocol_error_t *error)
                    {
                        (void)len;
                        (void)error;
                        memset(out, 0, sizeof(*out));
                        snprintf(out->session_id, sizeof(out->session_id), "sess_001");
                        snprintf(out->turn_id, sizeof(out->turn_id), "turn_001");
                        if (strstr(json, "session_start_ack") != NULL) {
                            out->type = PROTOCOL_MSG_SESSION_START_ACK;
                            out->accepted = true;
                            return ESP_OK;
                        }
                        if (strstr(json, "turn_new") != NULL) {
                            out->type = PROTOCOL_MSG_TURN_NEW;
                            snprintf(out->text, sizeof(out->text), "tell a long story");
                            return ESP_OK;
                        }
                        if (strstr(json, "output_text") != NULL) {
                            out->type = PROTOCOL_MSG_OUTPUT_TEXT;
                            snprintf(out->text, sizeof(out->text), "old story chunk");
                            return ESP_OK;
                        }
                        if (strstr(json, "turn_done") != NULL) {
                            out->type = PROTOCOL_MSG_TURN_DONE;
                            return ESP_OK;
                        }
                        if (strstr(json, "turn_terminate_ack") != NULL) {
                            out->type = PROTOCOL_MSG_TURN_TERMINATE_ACK;
                            out->accepted = strstr(json, "\"accepted\":true") != NULL;
                            snprintf(out->reason, sizeof(out->reason), "key_click");
                            return ESP_OK;
                        }
                        return ESP_FAIL;
                    }

                    esp_err_t session_test_on_send_json(const char *json, size_t len)
                    {
                        if (strstr(json, "turn_terminate") != NULL) {
                            if (strstr(json, "\"session_id\":\"sess_001\"") == NULL ||
                                strstr(json, "\"turn_id\":\"turn_001\"") == NULL ||
                                strstr(json, "\"reason\":\"key_click\"") == NULL) {
                                printf("bad turn_terminate json=%.*s\n", (int)len, json);
                                return ESP_FAIL;
                            }
                            terminate_json_calls++;
                            return ESP_OK;
                        }
                        send_json_calls++;
                        return ESP_OK;
                    }

                    void session_test_on_streaming_enabled(bool enabled)
                    {
                        if (!enabled) {
                            publish_disable_calls++;
                        }
                    }

                    void session_test_on_downlink_clear(void)
                    {
                        downlink_clear_calls++;
                    }

                    esp_err_t session_test_on_downlink_enabled(bool enabled)
                    {
                        if (enabled) {
                            downlink_enable_calls++;
                        } else {
                            downlink_disable_calls++;
                        }
                        return ESP_OK;
                    }

                    esp_err_t session_test_on_uplink_clear(void)
                    {
                        uplink_clear_calls++;
                        return ESP_OK;
                    }

                    int main(void)
                    {
                        session_test_reset();
                        session_config_t config = {
                            .client_id = "client_001",
                            .websocket_uri = "ws://127.0.0.1:8765/ws",
                            .update_cb = on_session_update,
                        };
                        if (session_start(&config) != ESP_OK) return 1;
                        if (session_test_feed_json("{\"type\":\"session_start_ack\"}") != ESP_OK) return 2;
                        if (session_test_feed_json("{\"type\":\"turn_new\"}") != ESP_OK) return 3;
                        if (session_test_feed_json("{\"type\":\"output_text\"}") != ESP_OK) return 4;
                        if (session_test_set_audio_publish(true) != ESP_OK) return 5;

                        send_json_calls = 0;
                        terminate_json_calls = 0;
                        downlink_enable_calls = 0;
                        downlink_disable_calls = 0;
                        uplink_clear_calls = 0;
                        if (session_terminate_turn("key_click") != ESP_OK) return 6;
                        session_snapshot_t interrupted = session_get_snapshot();
                        if (interrupted.state != SESSION_STATE_LISTENING ||
                            interrupted.output_context_active ||
                            interrupted.output_pending_done ||
                            interrupted.output_playback_active ||
                            interrupted.audio_publish_enabled ||
                            interrupted.streaming_enabled ||
                            strcmp(interrupted.active_turn_id, "-1") != 0 ||
                            interrupted.input_text[0] != '\0') {
                            printf("bad interrupt state=%d ctx=%d pending=%d playback=%d publish=%d stream=%d turn=%s input=%s\n",
                                   interrupted.state,
                                   interrupted.output_context_active,
                                   interrupted.output_pending_done,
                                   interrupted.output_playback_active,
                                   interrupted.audio_publish_enabled,
                                   interrupted.streaming_enabled,
                                   interrupted.active_turn_id,
                                   interrupted.input_text);
                            return 7;
                        }
                        if (downlink_clear_calls != 1 ||
                            downlink_disable_calls != 1 ||
                            publish_disable_calls < 1 ||
                            uplink_clear_calls != 1) {
                            printf("clear=%d downlink_disable=%d publish_disable=%d uplink_clear=%d\n",
                                   downlink_clear_calls,
                                   downlink_disable_calls,
                                   publish_disable_calls,
                                   uplink_clear_calls);
                            return 8;
                        }
                        if (send_json_calls != 0 || terminate_json_calls != 1) {
                            printf("json calls=%d terminate_json_calls=%d\n", send_json_calls, terminate_json_calls);
                            return 9;
                        }

                        if (session_test_feed_json("{\"type\":\"turn_terminate_ack\",\"accepted\":true}") != ESP_OK) return 10;
                        session_snapshot_t acked = session_get_snapshot();
                        if (acked.state != SESSION_STATE_LISTENING ||
                            acked.output_context_active ||
                            acked.last_error != ESP_OK) {
                            printf("ack changed state=%d ctx=%d err=%d\n",
                                   acked.state,
                                   acked.output_context_active,
                                   acked.last_error);
                            return 11;
                        }

                        if (session_test_feed_json("{\"type\":\"output_text\"}") != ESP_OK) return 10;
                        session_snapshot_t late_text = session_get_snapshot();
                        if (late_text.state != SESSION_STATE_LISTENING || late_text.output_context_active) {
                            printf("late output revived state=%d ctx=%d\n", late_text.state, late_text.output_context_active);
                            return 12;
                        }
                        if (downlink_enable_calls != 0) {
                            printf("late output re-enabled downlink=%d\n", downlink_enable_calls);
                            return 13;
                        }
                        if (session_test_feed_json("{\"type\":\"turn_done\"}") != ESP_OK) return 13;
                        session_snapshot_t late_done = session_get_snapshot();
                        if (late_done.state != SESSION_STATE_LISTENING || late_done.last_error != ESP_OK) {
                            printf("late done changed state=%d err=%d\n", late_done.state, late_done.last_error);
                            return 15;
                        }
                        if (downlink_enable_calls != 0) {
                            printf("downlink_enable=%d\n", downlink_enable_calls);
                            return 16;
                        }
                        if (session_test_feed_json("{\"type\":\"output_text\"}") != ESP_OK) return 16;
                        session_snapshot_t after_done_text = session_get_snapshot();
                        if (after_done_text.state != SESSION_STATE_LISTENING || after_done_text.output_context_active) {
                            printf("post-done output revived state=%d ctx=%d\n",
                                   after_done_text.state,
                                   after_done_text.output_context_active);
                            return 18;
                        }
                        if (session_test_feed_json("{\"type\":\"turn_new\"}") != ESP_OK) return 18;
                        if (downlink_enable_calls != 1) {
                            printf("new turn downlink_enable=%d\n", downlink_enable_calls);
                            return 19;
                        }
                        if (update_count < 4) {
                            printf("too few updates=%d\n", update_count);
                            return 20;
                        }
                        return 0;
                    }
                    """
                ),
                encoding="utf-8",
            )
            exe = tmp / "session_t29.exe"
            compile_cmd = [
                "gcc",
                "-DSESSION_HOST_TEST=1",
                "-std=c11",
                "-Wall",
                "-Wextra",
                "-I",
                str(tmp),
                "-I",
                str(ROOT / "components" / "service" / "include"),
                str(tmp / "session_t29.c"),
                str(ROOT / "components" / "service" / "src" / "session" / "session.c"),
                "-o",
                str(exe),
            ]
            proc = subprocess.run(compile_cmd, cwd=ROOT, text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
            build_output = proc.stdout
            require(proc.returncode == 0, f"compile failed\n{build_output}")
            run = subprocess.run([str(exe)], cwd=ROOT, text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
            build_output += run.stdout
            require(run.returncode == 0, f"harness failed exit={run.returncode}\n{run.stdout}")
        result = "PASS"
        return 0
    except Exception as exc:
        reason = f"{type(exc).__name__}: {exc}"
        return 1
    finally:
        print(f"CASE: {CASE_ID}")
        print(f"RESULT: {result}")
        print(f"REASON: {reason}")
        if build_output.strip():
            print("BUILD_OUTPUT_BEGIN")
            print(build_output.rstrip())
            print("BUILD_OUTPUT_END")


if __name__ == "__main__":
    sys.exit(main())
