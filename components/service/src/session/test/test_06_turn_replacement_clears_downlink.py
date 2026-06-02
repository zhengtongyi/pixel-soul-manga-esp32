#!/usr/bin/env python3
"""T06: A new turn_new while SPEAKING clears downlink without changing audio publish."""

from __future__ import annotations

import pathlib
import subprocess
import sys
import tempfile
import textwrap


CASE_ID = "T06_TURN_REPLACEMENT_CLEARS_DOWNLINK"
ROOT = pathlib.Path(__file__).resolve().parents[5]


def require(condition: bool, reason: str) -> None:
    if not condition:
        raise AssertionError(reason)


def main() -> int:
    result = "FAIL"
    reason = ""
    build_output = ""
    try:
        with tempfile.TemporaryDirectory(prefix="session_t06_") as tmp_name:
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
                    typedef enum {
                        PROTOCOL_MSG_UNKNOWN = 0,
                        PROTOCOL_MSG_SESSION_START_ACK,
                        PROTOCOL_MSG_TURN_NEW,
                        PROTOCOL_MSG_OUTPUT_TEXT,
                    } protocol_msg_type_t;
                    typedef struct {
                        protocol_msg_type_t type;
                        bool accepted;
                        char session_id[PROTOCOL_ID_MAX_LEN];
                        char turn_id[PROTOCOL_ID_MAX_LEN];
                        char text[256];
                    } protocol_message_t;
                    typedef struct {
                        char code[40];
                        char message[128];
                        bool retryable;
                        char scope[16];
                    } protocol_error_t;
                    esp_err_t protocol_build_session_start(const char *client_id, const char *trace_id, char *out, size_t out_size, size_t *out_len);
                    esp_err_t protocol_build_wake_start(const char *session_id, const char *trace_id, const char *reason, bool cold_start_warmup, char *out, size_t out_size, size_t *out_len);
                    esp_err_t protocol_parse_text(const char *json, size_t len, protocol_message_t *out, protocol_error_t *error);
                    """
                ),
                encoding="utf-8",
            )
            (tmp / "session_t06.c").write_text(
                textwrap.dedent(
                    r"""
                    #include <stdbool.h>
                    #include <stdio.h>
                    #include <string.h>

                    #include "session.h"

                    static int turn_number;
                    static int downlink_clear_calls;
                    static int streaming_disabled_calls;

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
                        if (strstr(json, "session_start_ack") != NULL) {
                            out->type = PROTOCOL_MSG_SESSION_START_ACK;
                            out->accepted = true;
                            snprintf(out->session_id, sizeof(out->session_id), "sess_001");
                            return ESP_OK;
                        }
                        if (strstr(json, "turn_new") != NULL) {
                            turn_number++;
                            out->type = PROTOCOL_MSG_TURN_NEW;
                            snprintf(out->session_id, sizeof(out->session_id), "sess_001");
                            snprintf(out->turn_id, sizeof(out->turn_id), "turn_%03d", turn_number);
                            snprintf(out->text, sizeof(out->text), "replacement question");
                            return ESP_OK;
                        }
                        if (strstr(json, "output_text") != NULL) {
                            out->type = PROTOCOL_MSG_OUTPUT_TEXT;
                            snprintf(out->session_id, sizeof(out->session_id), "sess_001");
                            snprintf(out->turn_id, sizeof(out->turn_id), "turn_001");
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
                        if (!enabled) {
                            streaming_disabled_calls++;
                        }
                    }

                    void session_test_on_downlink_clear(void)
                    {
                        downlink_clear_calls++;
                    }

                    int main(void)
                    {
                        session_test_reset();
                        session_config_t config = {
                            .client_id = "client_001",
                            .websocket_uri = "ws://127.0.0.1:8765/ws",
                        };
                        if (session_start(&config) != ESP_OK ||
                            session_test_feed_json("{\"type\":\"session_start_ack\"}") != ESP_OK ||
                            session_test_feed_json("{\"type\":\"turn_new\"}") != ESP_OK ||
                            session_test_feed_json("{\"type\":\"output_text\"}") != ESP_OK) {
                            printf("setup failed\n");
                            return 1;
                        }
                        if (session_test_feed_json("{\"type\":\"turn_new\"}") != ESP_OK) {
                            printf("replacement turn_new failed\n");
                            return 2;
                        }
                        session_snapshot_t snap = session_get_snapshot();
                        if (snap.state != SESSION_STATE_THINKING || strcmp(snap.active_turn_id, "turn_002") != 0) {
                            printf("bad state=%d turn=%s\n", snap.state, snap.active_turn_id);
                            return 3;
                        }
                        if (downlink_clear_calls != 1) {
                            printf("downlink clear calls=%d\n", downlink_clear_calls);
                            return 4;
                        }
                        if (snap.streaming_enabled || streaming_disabled_calls != 0) {
                            printf("bad streaming snapshot=%d disabled_calls=%d\n", snap.streaming_enabled, streaming_disabled_calls);
                            return 5;
                        }
                        return 0;
                    }
                    """
                ),
                encoding="utf-8",
            )
            exe = tmp / "session_t06.exe"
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
                str(tmp / "session_t06.c"),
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
