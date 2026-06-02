#!/usr/bin/env python3
"""T02: Session start sends session_start, handles ack, sends wake_start, and enters LISTENING without uplink."""

from __future__ import annotations

import pathlib
import subprocess
import sys
import tempfile
import textwrap


CASE_ID = "T02_SESSION_START_TO_LISTENING"
ROOT = pathlib.Path(__file__).resolve().parents[5]


def require(condition: bool, reason: str) -> None:
    if not condition:
        raise AssertionError(reason)


def main() -> int:
    result = "FAIL"
    reason = ""
    build_output = ""
    try:
        with tempfile.TemporaryDirectory(prefix="session_t02_") as tmp_name:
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
            (tmp / "ringbuf.h").write_text(
                "#pragma once\ntypedef void *ringbuf_handle_t;\n",
                encoding="utf-8",
            )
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
            (tmp / "session_t02.c").write_text(
                textwrap.dedent(
                    r"""
                    #include <stdbool.h>
                    #include <stdio.h>
                    #include <string.h>

                    #include "session.h"

                    static char sent_json[2][PROTOCOL_JSON_MAX_LEN];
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
                        if (sent_count < 2) {
                            memcpy(sent_json[sent_count], json, len);
                            sent_json[sent_count][len] = '\0';
                        }
                        sent_count++;
                        return ESP_OK;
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
                        if (sent_count != 1 || strstr(sent_json[0], "session_start") == NULL) {
                            printf("missing session_start sent_count=%u first=%s\n", (unsigned)sent_count, sent_json[0]);
                            return 2;
                        }
                        if (streaming_call_count != 0) {
                            printf("streaming opened before ack\n");
                            return 3;
                        }
                        if (session_test_feed_json("{\"type\":\"session_start_ack\"}") != ESP_OK) {
                            printf("feed ack failed\n");
                            return 4;
                        }
                        session_snapshot_t snap = session_get_snapshot();
                        if (snap.state != SESSION_STATE_LISTENING || !snap.session_active || !snap.wake_sent || snap.streaming_enabled) {
                            printf("bad snapshot state=%d active=%d wake=%d streaming=%d\n", snap.state, snap.session_active, snap.wake_sent, snap.streaming_enabled);
                            return 5;
                        }
                        if (strcmp(snap.session_id, "sess_001") != 0) {
                            printf("bad session_id=%s\n", snap.session_id);
                            return 6;
                        }
                        if (sent_count != 2 || strstr(sent_json[1], "wake_start") == NULL || strstr(sent_json[1], "sess_001") == NULL) {
                            printf("missing wake_start sent_count=%u second=%s\n", (unsigned)sent_count, sent_json[1]);
                            return 7;
                        }
                        if (streaming_call_count != 0) {
                            printf("streaming call count=%d\n", streaming_call_count);
                            return 8;
                        }
                        return 0;
                    }
                    """
                ),
                encoding="utf-8",
            )
            exe = tmp / "session_t02.exe"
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
                str(tmp / "session_t02.c"),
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
