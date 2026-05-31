#!/usr/bin/env python3
"""T03: Session does not enable streaming when wake_start send fails."""

from __future__ import annotations

import pathlib
import subprocess
import sys
import tempfile
import textwrap


CASE_ID = "T03_WAKE_START_BEFORE_STREAMING"
ROOT = pathlib.Path(__file__).resolve().parents[5]


def require(condition: bool, reason: str) -> None:
    if not condition:
        raise AssertionError(reason)


def main() -> int:
    result = "FAIL"
    reason = ""
    build_output = ""
    try:
        with tempfile.TemporaryDirectory(prefix="session_t03_") as tmp_name:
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
                    } protocol_msg_type_t;
                    typedef struct {
                        protocol_msg_type_t type;
                        bool accepted;
                        char session_id[PROTOCOL_ID_MAX_LEN];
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
            (tmp / "session_t03.c").write_text(
                textwrap.dedent(
                    r"""
                    #include <stdbool.h>
                    #include <stdio.h>
                    #include <string.h>

                    #include "session.h"

                    static size_t sent_count;
                    static int streaming_call_count;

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
                        if (strstr(json, "session_start_ack") == NULL) {
                            return ESP_FAIL;
                        }
                        out->type = PROTOCOL_MSG_SESSION_START_ACK;
                        out->accepted = true;
                        snprintf(out->session_id, sizeof(out->session_id), "sess_001");
                        return ESP_OK;
                    }

                    esp_err_t session_test_on_send_json(const char *json, size_t len)
                    {
                        (void)json;
                        (void)len;
                        sent_count++;
                        return sent_count == 2 ? ESP_FAIL : ESP_OK;
                    }

                    void session_test_on_streaming_enabled(bool enabled)
                    {
                        if (enabled) {
                            streaming_call_count++;
                        }
                    }

                    int main(void)
                    {
                        session_test_reset();
                        session_config_t config = {
                            .client_id = "client_001",
                            .websocket_uri = "ws://127.0.0.1:8765/ws",
                        };
                        if (session_start(&config) != ESP_OK) {
                            printf("session_start failed\n");
                            return 1;
                        }
                        esp_err_t ret = session_test_feed_json("{\"type\":\"session_start_ack\"}");
                        if (ret == ESP_OK) {
                            printf("feed ack unexpectedly succeeded\n");
                            return 2;
                        }
                        session_snapshot_t snap = session_get_snapshot();
                        if (streaming_call_count != 0 || snap.streaming_enabled || snap.wake_sent || snap.state != SESSION_STATE_ERROR) {
                            printf("bad failure behavior state=%d wake=%d streaming=%d calls=%d\n", snap.state, snap.wake_sent, snap.streaming_enabled, streaming_call_count);
                            return 3;
                        }
                        return 0;
                    }
                    """
                ),
                encoding="utf-8",
            )
            exe = tmp / "session_t03.exe"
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
                str(tmp / "session_t03.c"),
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
