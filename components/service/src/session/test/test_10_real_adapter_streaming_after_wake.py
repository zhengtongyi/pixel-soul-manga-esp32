#!/usr/bin/env python3
"""T10: Non-host Session waits for voice activity before enabling audio publish."""

from __future__ import annotations

import pathlib
import subprocess
import sys
import tempfile
import textwrap


CASE_ID = "T10_REAL_ADAPTER_WAITS_FOR_VOICE_ACTIVITY_PUBLISH"
ROOT = pathlib.Path(__file__).resolve().parents[5]


def require(condition: bool, reason: str) -> None:
    if not condition:
        raise AssertionError(reason)


def main() -> int:
    result = "FAIL"
    reason = ""
    build_output = ""
    try:
        with tempfile.TemporaryDirectory(prefix="session_t10_") as tmp_name:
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
                    typedef struct { char code[40]; char message[128]; bool retryable; char scope[16]; } protocol_error_t;
                    typedef struct { protocol_msg_type_t type; bool accepted; char session_id[PROTOCOL_ID_MAX_LEN]; char turn_id[PROTOCOL_ID_MAX_LEN]; protocol_error_t error; } protocol_message_t;
                    esp_err_t protocol_build_session_start(const char *client_id, const char *trace_id, char *out, size_t out_size, size_t *out_len);
                    esp_err_t protocol_build_wake_start(const char *session_id, const char *trace_id, const char *reason, bool cold_start_warmup, char *out, size_t out_size, size_t *out_len);
                    esp_err_t protocol_parse_text(const char *json, size_t len, protocol_message_t *out, protocol_error_t *error);
                    """
                ),
                encoding="utf-8",
            )
            (tmp / "session_t10.c").write_text(
                textwrap.dedent(
                    r"""
                    #include <stdbool.h>
                    #include <stdio.h>
                    #include <string.h>

                    #include "session.h"

                    static int send_count;
                    static int stream_enable_count;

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
                            if (strstr(json, "turn_done") != NULL) {
                                out->type = PROTOCOL_MSG_TURN_DONE;
                                snprintf(out->session_id, sizeof(out->session_id), "sess_001");
                                snprintf(out->turn_id, sizeof(out->turn_id), "turn_001");
                                return ESP_OK;
                            }
                            return ESP_FAIL;
                        }
                        out->type = PROTOCOL_MSG_SESSION_START_ACK;
                        out->accepted = true;
                        snprintf(out->session_id, sizeof(out->session_id), "sess_001");
                        return ESP_OK;
                    }

                    esp_err_t session_adapter_start_transport(const session_config_t *config)
                    {
                        return config != NULL && config->websocket_uri != NULL ? ESP_OK : ESP_ERR_INVALID_ARG;
                    }

                    esp_err_t session_adapter_send_json(const char *json, size_t len)
                    {
                        (void)len;
                        send_count++;
                        if (stream_enable_count != 0) {
                            printf("streaming enabled before first output_text json=%s\n", json);
                            return ESP_FAIL;
                        }
                        return ESP_OK;
                    }

                    esp_err_t session_adapter_set_audio_publish_enabled(bool enabled)
                    {
                        if (enabled) {
                            stream_enable_count++;
                        }
                        return ESP_OK;
                    }

                    esp_err_t session_adapter_close_transport(void)
                    {
                        return ESP_OK;
                    }

                    esp_err_t session_adapter_clear_downlink(void)
                    {
                        return ESP_OK;
                    }

                    esp_err_t session_adapter_stop_downlink(void)
                    {
                        return ESP_OK;
                    }

                    int main(void)
                    {
                        session_config_t config = {
                            .client_id = "client_001",
                            .websocket_uri = "ws://127.0.0.1:8765/ws",
                        };
                        if (session_start(&config) != ESP_OK) {
                            printf("session_start failed\n");
                            return 1;
                        }
                        if (stream_enable_count != 0 || send_count != 1) {
                            printf("bad before ack send=%d stream=%d\n", send_count, stream_enable_count);
                            return 2;
                        }
                        session_ws_rx_item_t ack = {
                            .type = SESSION_WS_RX_JSON,
                        };
                        snprintf(ack.data, sizeof(ack.data), "{\"type\":\"session_start_ack\"}");
                        if (session_handle_websocket_rx(&ack) != ESP_OK) {
                            printf("feed ack failed\n");
                            return 3;
                        }
                        session_snapshot_t snap = session_get_snapshot();
                        if (send_count != 2 || stream_enable_count != 0 || snap.state != SESSION_STATE_LISTENING || snap.streaming_enabled) {
                            printf("bad after ack send=%d stream=%d state=%d snapshot_stream=%d\n", send_count, stream_enable_count, snap.state, snap.streaming_enabled);
                            return 4;
                        }
                        if (session_handle_websocket_rx(&(session_ws_rx_item_t){.type = SESSION_WS_RX_JSON, .data = "{\"type\":\"turn_new\"}"}) != ESP_OK) {
                            printf("feed turn_new failed\n");
                            return 5;
                        }
                        if (session_handle_websocket_rx(&(session_ws_rx_item_t){.type = SESSION_WS_RX_JSON, .data = "{\"type\":\"output_text\"}"}) != ESP_OK) {
                            printf("feed output_text failed\n");
                            return 6;
                        }
                        snap = session_get_snapshot();
                        if (stream_enable_count != 0 || snap.state != SESSION_STATE_SPEAKING || snap.streaming_enabled) {
                            printf("bad after output_text stream=%d state=%d snapshot_stream=%d\n", stream_enable_count, snap.state, snap.streaming_enabled);
                            return 7;
                        }
                        if (session_handle_websocket_rx(&(session_ws_rx_item_t){.type = SESSION_WS_RX_JSON, .data = "{\"type\":\"turn_done\"}"}) != ESP_OK) {
                            printf("feed turn_done failed\n");
                            return 8;
                        }
                        snap = session_get_snapshot();
                        if (stream_enable_count != 0 || snap.state != SESSION_STATE_LISTENING || snap.streaming_enabled) {
                            printf("bad after turn_done stream=%d state=%d snapshot_stream=%d\n", stream_enable_count, snap.state, snap.streaming_enabled);
                            return 9;
                        }
                        return 0;
                    }
                    """
                ),
                encoding="utf-8",
            )
            exe = tmp / "session_t10.exe"
            compile_cmd = [
                "gcc",
                "-std=c11",
                "-Wall",
                "-Wextra",
                "-I",
                str(tmp),
                "-I",
                str(ROOT / "components" / "service" / "include"),
                str(tmp / "session_t10.c"),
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
