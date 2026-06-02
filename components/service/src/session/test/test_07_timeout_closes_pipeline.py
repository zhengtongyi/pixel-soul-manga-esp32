#!/usr/bin/env python3
"""T07: Session idle timeout closes the pipeline and returns IDLE."""

from __future__ import annotations

import pathlib
import subprocess
import sys
import tempfile
import textwrap


CASE_ID = "T07_TIMEOUT_CLOSES_PIPELINE"
ROOT = pathlib.Path(__file__).resolve().parents[5]


def require(condition: bool, reason: str) -> None:
    if not condition:
        raise AssertionError(reason)


def main() -> int:
    result = "FAIL"
    reason = ""
    build_output = ""
    try:
        with tempfile.TemporaryDirectory(prefix="session_t07_") as tmp_name:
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
            (tmp / "websocket_task.h").write_text(
                textwrap.dedent(
                    """
                    #pragma once
                    #include <stddef.h>
                    #include "esp_err.h"
                    typedef enum {
                        WEBSOCKET_RX_JSON = 0,
                        WEBSOCKET_RX_CLOSED,
                        WEBSOCKET_RX_ERROR,
                        WEBSOCKET_RX_IDLE_TIMEOUT,
                    } websocket_rx_type_t;
                    typedef struct {
                        websocket_rx_type_t type;
                        esp_err_t error;
                        size_t len;
                        char data[1024];
                    } websocket_rx_item_t;
                    """
                ),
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
                        PROTOCOL_MSG_TURN_NEW,
                        PROTOCOL_MSG_OUTPUT_TEXT,
                    } protocol_msg_type_t;
                    typedef struct {
                        protocol_msg_type_t type;
                        bool accepted;
                        char session_id[PROTOCOL_ID_MAX_LEN];
                        char turn_id[PROTOCOL_ID_MAX_LEN];
                    } protocol_message_t;
                    typedef struct {
                        char code[40];
                        char message[128];
                        bool retryable;
                        char scope[16];
                    } protocol_error_t;
                    esp_err_t protocol_build_session_start(const char *client_id, const char *trace_id, char *out, size_t out_size, size_t *out_len);
                    esp_err_t protocol_build_wake_start(const char *session_id, const char *trace_id, const char *reason, bool cold_start_warmup, char *out, size_t out_size, size_t *out_len);
                    esp_err_t protocol_build_session_close(const char *session_id, const char *trace_id, const char *reason, char *out, size_t out_size, size_t *out_len);
                    esp_err_t protocol_parse_text(const char *json, size_t len, protocol_message_t *out, protocol_error_t *error);
                    """
                ),
                encoding="utf-8",
            )
            (tmp / "session_t07.c").write_text(
                textwrap.dedent(
                    r"""
                    #include <stdbool.h>
                    #include <stdio.h>
                    #include <string.h>

                    #include "session.h"

                    static int streaming_enabled_calls;
                    static int streaming_disabled_calls;
                    static int session_close_sent;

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
                        (void)trace_id;
                        int n = snprintf(out, out_size, "{\"type\":\"session_close\",\"session_id\":\"%s\",\"reason\":\"%s\"}", session_id, reason);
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
                            out->type = PROTOCOL_MSG_TURN_NEW;
                            snprintf(out->session_id, sizeof(out->session_id), "sess_001");
                            snprintf(out->turn_id, sizeof(out->turn_id), "turn_001");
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
                        (void)len;
                        if (strstr(json, "session_close") != NULL && strstr(json, "server_message_timeout") != NULL) {
                            session_close_sent++;
                        }
                        return ESP_OK;
                    }

                    void session_test_on_streaming_enabled(bool enabled)
                    {
                        if (enabled) {
                            streaming_enabled_calls++;
                        } else {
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
                        if (session_start(&config) != ESP_OK ||
                            session_test_feed_json("{\"type\":\"session_start_ack\"}") != ESP_OK ||
                            session_test_feed_json("{\"type\":\"turn_new\"}") != ESP_OK ||
                            session_test_feed_json("{\"type\":\"output_text\"}") != ESP_OK) {
                            printf("setup failed\n");
                            return 1;
                        }
                        if (session_set_audio_publish_enabled(true) != ESP_OK) {
                            printf("publish enable failed\n");
                            return 6;
                        }
                        session_ws_rx_item_t timeout = {
                            .type = SESSION_WS_RX_IDLE_TIMEOUT,
                        };
                        if (session_test_feed_websocket_rx(&timeout) != ESP_OK) {
                            printf("timeout feed failed\n");
                            return 2;
                        }
                        session_snapshot_t snap = session_get_snapshot();
                        if (snap.state != SESSION_STATE_IDLE || snap.session_active || snap.streaming_enabled || snap.wake_sent) {
                            printf("bad snapshot state=%d active=%d wake=%d streaming=%d\n", snap.state, snap.session_active, snap.wake_sent, snap.streaming_enabled);
                            return 3;
                        }
                        if (streaming_enabled_calls != 1 || streaming_disabled_calls != 1) {
                            printf("bad streaming calls enable=%d disable=%d\n", streaming_enabled_calls, streaming_disabled_calls);
                            return 7;
                        }
                        if (session_close_sent != 1) {
                            printf("session_close_sent=%d\n", session_close_sent);
                            return 5;
                        }
                        return 0;
                    }
                    """
                ),
                encoding="utf-8",
            )
            exe = tmp / "session_t07.exe"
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
                str(tmp / "session_t07.c"),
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
