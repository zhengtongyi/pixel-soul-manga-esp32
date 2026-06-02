#!/usr/bin/env python3
"""T12: Session App projection shows ASR text and uses larger audio buffers."""

from __future__ import annotations

import pathlib
import re
import sys


CASE_ID = "T12_SESSION_THINKING_TEXT_AND_AUDIO_BUFFERS"
ROOT = pathlib.Path(__file__).resolve().parents[3]
CTRL_C = ROOT / "components" / "app_application" / "src" / "app_session_controller.c"
SESSION_H = ROOT / "components" / "service" / "include" / "session.h"
WS_C = ROOT / "components" / "service" / "src" / "websocket" / "websocket_task.c"
TTS_C = ROOT / "components" / "service" / "src" / "player" / "tts_player.c"


def require(condition: bool, reason: str) -> None:
    if not condition:
        raise AssertionError(reason)


def function_body(source: str, name: str) -> str:
    match = re.search(rf"(?:static\s+)?(?:void|esp_err_t|bool)\s+{name}\([^)]*\)\s*\{{", source)
    require(match is not None, f"missing function {name}")

    start = match.start()
    depth = 0
    for index in range(match.end() - 1, len(source)):
        char = source[index]
        if char == "{":
            depth += 1
        elif char == "}":
            depth -= 1
            if depth == 0:
                return source[start : index + 1]
    raise AssertionError(f"unterminated function {name}")


def main() -> int:
    result = "FAIL"
    reason = ""
    try:
        ctrl = CTRL_C.read_text(encoding="utf-8")
        session_h = SESSION_H.read_text(encoding="utf-8")
        ws = WS_C.read_text(encoding="utf-8")
        tts = TTS_C.read_text(encoding="utf-8")

        get_ai = function_body(ctrl, "app_session_controller_get_ai_model")
        ws_rx_write = function_body(ws, "websocket_write_rx_audio")
        ws_tx_get = function_body(ws, "websocket_audio_tx_ringbuf_get")
        tts_set_volume = function_body(tts, "tts_player_set_volume")

        require("char input_text[PROTOCOL_TEXT_MAX_LEN];" in session_h,
                "session snapshot must expose ASR input_text")
        require(re.search(r"#define\s+APP_SESSION_AUDIO_TX_BLOCKS\s+128", ctrl) is not None,
                "audio tx ringbuf must be 128 blocks")
        require(re.search(r"#define\s+APP_SESSION_AUDIO_RX_BLOCKS\s+256", ctrl) is not None,
                "audio rx ringbuf must be 256 blocks")

        require("SESSION_STATE_THINKING" in get_ai,
                "AI model projection must handle THINKING")
        require("snap.input_text[0] != '\\0'" in get_ai,
                "THINKING projection must check input_text")
        require('"THINKING: "' in ctrl,
                "THINKING projection must include ASR text")
        require("APP_AI_THINKING_PREFIX" in get_ai,
                "THINKING projection must use the bounded prefix helper")
        require('"THINKING..."' in get_ai,
                "THINKING projection must keep empty-text fallback")

        require(re.search(r"#define\s+WS_RX_AUDIO_WRITE_TIMEOUT_MS\s+100U", ws) is not None,
                "RX audio ringbuf write timeout must be 100ms")
        require("rb_bytes_filled(task->config.audio_rx_ringbuf)" in ws_rx_write,
                "RX write path must log rx filled bytes")
        require("rb_bytes_available(task->config.audio_rx_ringbuf)" in ws_rx_write,
                "RX write path must log rx available bytes")
        require("rb_bytes_filled(task->config.audio_tx_ringbuf)" in ws_tx_get,
                "TX drain path must log tx filled bytes")

        require("TTS_VOLUME" in tts_set_volume,
                "runtime TTS volume changes must be logged")

        result = "PASS"
        return 0
    except Exception as exc:
        reason = f"{type(exc).__name__}: {exc}"
        return 1
    finally:
        print(f"CASE: {CASE_ID}")
        print(f"RESULT: {result}")
        print(f"REASON: {reason}")


if __name__ == "__main__":
    sys.exit(main())
