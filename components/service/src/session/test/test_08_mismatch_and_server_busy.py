#!/usr/bin/env python3
"""T08: Session ignores mismatched close and keeps active on server_busy."""

from __future__ import annotations

import pathlib
import subprocess
import sys
import tempfile
import textwrap


CASE_ID = "T08_MISMATCH_AND_SERVER_BUSY"
ROOT = pathlib.Path(__file__).resolve().parents[5]


def require(condition: bool, reason: str) -> None:
    if not condition:
        raise AssertionError(reason)


def main() -> int:
    result = "FAIL"
    reason = ""
    build_output = ""
    try:
        with tempfile.TemporaryDirectory(prefix="session_t08_") as tmp_name:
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
                        PROTOCOL_MSG_SESSION_CLOSE,
                        PROTOCOL_MSG_ERROR,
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
                        protocol_error_t error;
                    } protocol_message_t;
                    esp_err_t protocol_build_session_start(const char *client_id, const char *trace_id, char *out, size_t out_size, size_t *out_len);
                    esp_err_t protocol_build_wake_start(const char *session_id, const char *trace_id, const char *reason, bool cold_start_warmup, char *out, size_t out_size, size_t *out_len);
                    esp_err_t protocol_build_error(const protocol_error_t *error, const char *session_id, const char *turn_id, const char *trace_id, char *out, size_t out_size, size_t *out_len);
                    esp_err_t protocol_parse_text(const char *json, size_t len, protocol_message_t *out, protocol_error_t *error);
                    """
                ),
                encoding="utf-8",
            )
            (tmp / "session_t08.c").write_text(
                textwrap.dedent(
                    r"""
                    #include <stdbool.h>
                    #include <stdio.h>
                    #include <string.h>

                    #include "session.h"

                    static int streaming_disabled_calls;
                    static int mismatch_error_sent;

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

                    esp_err_t protocol_build_error(const protocol_error_t *error, const char *session_id, const char *turn_id, const char *trace_id, char *out, size_t out_size, size_t *out_len)
                    {
                        (void)turn_id;
                        (void)trace_id;
                        int n = snprintf(out, out_size, "{\"type\":\"error\",\"code\":\"%s\",\"session_id\":\"%s\"}", error->code, session_id);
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
                        if (strstr(json, "wrong_close") != NULL) {
                            out->type = PROTOCOL_MSG_SESSION_CLOSE;
                            snprintf(out->session_id, sizeof(out->session_id), "sess_wrong");
                            return ESP_OK;
                        }
                        if (strstr(json, "server_busy") != NULL) {
                            out->type = PROTOCOL_MSG_ERROR;
                            snprintf(out->session_id, sizeof(out->session_id), "sess_001");
                            snprintf(out->error.code, sizeof(out->error.code), "server_busy");
                            snprintf(out->error.scope, sizeof(out->error.scope), "session");
                            out->error.retryable = true;
                            return ESP_OK;
                        }
                        return ESP_FAIL;
                    }

                    esp_err_t session_test_on_send_json(const char *json, size_t len)
                    {
                        (void)len;
                        if (strstr(json, "session_id_mismatch") != NULL) {
                            mismatch_error_sent++;
                        }
                        return ESP_OK;
                    }

                    void session_test_on_streaming_enabled(bool enabled)
                    {
                        if (!enabled) {
                            streaming_disabled_calls++;
                        }
                    }

                    int main(void)
                    {
                        session_test_reset();
                        session_config_t config = {
                            .client_id = "client_001",
                            .websocket_uri = "ws://127.0.0.1:8765/ws",
                        };
                        if (session_start(&config) != ESP_OK || session_test_feed_json("{\"type\":\"session_start_ack\"}") != ESP_OK) {
                            printf("setup failed\n");
                            return 1;
                        }
                        if (session_test_feed_json("wrong_close") != ESP_OK) {
                            printf("wrong close returned failure\n");
                            return 2;
                        }
                        session_snapshot_t after_close = session_get_snapshot();
                        if (after_close.state != SESSION_STATE_LISTENING || !after_close.session_active || after_close.streaming_enabled || mismatch_error_sent != 1) {
                            printf("bad mismatch state=%d active=%d streaming=%d mismatch=%d\n", after_close.state, after_close.session_active, after_close.streaming_enabled, mismatch_error_sent);
                            return 3;
                        }
                        if (session_test_feed_json("server_busy") != ESP_OK) {
                            printf("server_busy returned failure\n");
                            return 4;
                        }
                        session_snapshot_t after_busy = session_get_snapshot();
                        if (after_busy.state != SESSION_STATE_LISTENING || !after_busy.session_active || after_busy.streaming_enabled || streaming_disabled_calls != 0) {
                            printf("bad busy state=%d active=%d streaming=%d disabled=%d\n", after_busy.state, after_busy.session_active, after_busy.streaming_enabled, streaming_disabled_calls);
                            return 5;
                        }
                        return 0;
                    }
                    """
                ),
                encoding="utf-8",
            )
            exe = tmp / "session_t08.exe"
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
                str(tmp / "session_t08.c"),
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
