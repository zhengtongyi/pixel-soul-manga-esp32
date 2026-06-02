#!/usr/bin/env python3
"""T21: Session exposes output_text and notifies upper layers on state updates."""

from __future__ import annotations

import pathlib
import subprocess
import sys
import tempfile
import textwrap


CASE_ID = "T21_UPDATE_CALLBACK_AND_OUTPUT_TEXT"
ROOT = pathlib.Path(__file__).resolve().parents[5]


def require(condition: bool, reason: str) -> None:
    if not condition:
        raise AssertionError(reason)


def main() -> int:
    result = "FAIL"
    reason = ""
    build_output = ""
    try:
        with tempfile.TemporaryDirectory(prefix="session_t21_") as tmp_name:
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
                    typedef enum {
                        PROTOCOL_MSG_UNKNOWN = 0,
                        PROTOCOL_MSG_SESSION_START_ACK,
                        PROTOCOL_MSG_TURN_NEW,
                        PROTOCOL_MSG_OUTPUT_TEXT,
                        PROTOCOL_MSG_TURN_DONE,
                    } protocol_msg_type_t;
                    typedef struct {
                        char code[40];
                        char message[128];
                        bool retryable;
                        char scope[16];
                    } protocol_error_t;
                    typedef struct {
                        protocol_msg_type_t type;
                        bool accepted;
                        char session_id[PROTOCOL_ID_MAX_LEN];
                        char turn_id[PROTOCOL_ID_MAX_LEN];
                        char text[PROTOCOL_TEXT_MAX_LEN];
                        protocol_error_t error;
                    } protocol_message_t;
                    esp_err_t protocol_build_session_start(const char *client_id, const char *trace_id, char *out, size_t out_size, size_t *out_len);
                    esp_err_t protocol_build_wake_start(const char *session_id, const char *trace_id, const char *reason, bool cold_start_warmup, char *out, size_t out_size, size_t *out_len);
                    esp_err_t protocol_parse_text(const char *json, size_t len, protocol_message_t *out, protocol_error_t *error);
                    """
                ),
                encoding="utf-8",
            )
            (tmp / "session_t21.c").write_text(
                textwrap.dedent(
                    r"""
                    #include <stdbool.h>
                    #include <stdio.h>
                    #include <string.h>

                    #include "session.h"

                    static int update_count;
                    static session_state_t states[8];

                    static void on_session_update(void *ctx)
                    {
                        (void)ctx;
                        if (update_count < (int)(sizeof(states) / sizeof(states[0]))) {
                            states[update_count] = session_get_snapshot().state;
                        }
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
                            snprintf(out->text, sizeof(out->text), "hello from user");
                            return ESP_OK;
                        }
                        if (strstr(json, "output_text") != NULL) {
                            out->type = PROTOCOL_MSG_OUTPUT_TEXT;
                            snprintf(out->text, sizeof(out->text), "hello from cloud");
                            return ESP_OK;
                        }
                        if (strstr(json, "turn_done") != NULL) {
                            out->type = PROTOCOL_MSG_TURN_DONE;
                            return ESP_OK;
                        }
                        return ESP_FAIL;
                    }

                    esp_err_t session_test_on_send_json(const char *json, size_t len)
                    {
                        (void)json;
                        (void)len;
                        return ESP_OK;
                    }

                    void session_test_on_streaming_enabled(bool enabled)
                    {
                        (void)enabled;
                    }

                    int main(void)
                    {
                        session_test_reset();
                        session_config_t config = {
                            .client_id = "client_001",
                            .websocket_uri = "ws://127.0.0.1:8765/ws",
                            .update_cb = on_session_update,
                            .update_ctx = NULL,
                        };
                        if (session_start(&config) != ESP_OK) return 1;
                        if (session_test_feed_json("{\"type\":\"session_start_ack\"}") != ESP_OK) return 2;
                        if (session_test_feed_json("{\"type\":\"turn_new\"}") != ESP_OK) return 3;
                        if (session_test_feed_json("{\"type\":\"output_text\"}") != ESP_OK) return 4;

                        session_snapshot_t speaking = session_get_snapshot();
                        if (speaking.state != SESSION_STATE_SPEAKING) return 5;
                        if (strcmp(speaking.output_text, "hello from cloud") != 0) {
                            printf("bad output_text=%s\n", speaking.output_text);
                            return 6;
                        }
                        if (update_count < 3) {
                            printf("too few updates=%d\n", update_count);
                            return 7;
                        }
                        if (states[0] != SESSION_STATE_LISTENING ||
                            states[1] != SESSION_STATE_THINKING ||
                            states[2] != SESSION_STATE_SPEAKING) {
                            printf("bad states=%d,%d,%d updates=%d\n", states[0], states[1], states[2], update_count);
                            return 8;
                        }

                        if (session_test_feed_json("{\"type\":\"turn_done\"}") != ESP_OK) return 9;
                        session_snapshot_t done = session_get_snapshot();
                        if (done.state != SESSION_STATE_LISTENING || strcmp(done.output_text, "hello from cloud") != 0) {
                            printf("bad done state=%d output_text=%s\n", done.state, done.output_text);
                            return 10;
                        }
                        return 0;
                    }
                    """
                ),
                encoding="utf-8",
            )
            exe = tmp / "session_t21.exe"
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
                str(tmp / "session_t21.c"),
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
