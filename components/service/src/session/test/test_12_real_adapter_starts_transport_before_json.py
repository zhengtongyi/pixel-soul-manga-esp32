#!/usr/bin/env python3
"""T12: Non-host Session starts transport before sending session_start JSON."""

from __future__ import annotations

import pathlib
import subprocess
import sys
import tempfile
import textwrap


CASE_ID = "T12_REAL_ADAPTER_STARTS_TRANSPORT_BEFORE_JSON"
ROOT = pathlib.Path(__file__).resolve().parents[5]


def require(condition: bool, reason: str) -> None:
    if not condition:
        raise AssertionError(reason)


def main() -> int:
    result = "FAIL"
    reason = ""
    build_output = ""
    try:
        with tempfile.TemporaryDirectory(prefix="session_t12_") as tmp_name:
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
                    typedef enum { PROTOCOL_MSG_UNKNOWN = 0 } protocol_msg_type_t;
                    typedef struct { char code[40]; char message[128]; bool retryable; char scope[16]; } protocol_error_t;
                    typedef struct { protocol_msg_type_t type; bool accepted; char session_id[PROTOCOL_ID_MAX_LEN]; char turn_id[PROTOCOL_ID_MAX_LEN]; protocol_error_t error; } protocol_message_t;
                    esp_err_t protocol_build_session_start(const char *client_id, const char *trace_id, char *out, size_t out_size, size_t *out_len);
                    """
                ),
                encoding="utf-8",
            )
            (tmp / "session_t12.c").write_text(
                textwrap.dedent(
                    r"""
                    #include <stdbool.h>
                    #include <stdio.h>
                    #include <string.h>

                    #include "session.h"

                    static int transport_started;
                    static int sent_json_count;

                    esp_err_t protocol_build_session_start(const char *client_id, const char *trace_id, char *out, size_t out_size, size_t *out_len)
                    {
                        (void)trace_id;
                        int n = snprintf(out, out_size, "{\"type\":\"session_start\",\"client_id\":\"%s\"}", client_id);
                        *out_len = (size_t)n;
                        return n > 0 && (size_t)n < out_size ? ESP_OK : ESP_FAIL;
                    }

                    esp_err_t session_adapter_start_transport(const session_config_t *config)
                    {
                        if (config == NULL || config->websocket_uri == NULL) {
                            return ESP_ERR_INVALID_ARG;
                        }
                        transport_started++;
                        return ESP_OK;
                    }

                    esp_err_t session_adapter_send_json(const char *json, size_t len)
                    {
                        (void)len;
                        if (transport_started != 1) {
                            printf("send before transport json=%s\n", json);
                            return ESP_FAIL;
                        }
                        sent_json_count++;
                        return ESP_OK;
                    }

                    esp_err_t session_adapter_set_audio_publish_enabled(bool enabled)
                    {
                        (void)enabled;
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
                        esp_err_t ret = session_start(&config);
                        if (ret != ESP_OK) {
                            printf("session_start ret=%d\n", ret);
                            return 1;
                        }
                        if (transport_started != 1 || sent_json_count != 1) {
                            printf("bad counts transport=%d send=%d\n", transport_started, sent_json_count);
                            return 2;
                        }
                        return 0;
                    }
                    """
                ),
                encoding="utf-8",
            )
            exe = tmp / "session_t12.exe"
            compile_cmd = [
                "gcc",
                "-std=c11",
                "-Wall",
                "-Wextra",
                "-I",
                str(tmp),
                "-I",
                str(ROOT / "components" / "service" / "include"),
                str(tmp / "session_t12.c"),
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
