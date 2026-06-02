#!/usr/bin/env python3
"""T23: Session exposes local output ducking without changing cloud protocol."""

from __future__ import annotations

import pathlib
import re
import sys


CASE_ID = "SESSION_T23_OUTPUT_DUCKING_STATIC"
REPO_ROOT = pathlib.Path(__file__).resolve().parents[5]
SESSION_HEADER = REPO_ROOT / "components" / "service" / "include" / "session.h"
SESSION_INTERNAL = REPO_ROOT / "components" / "service" / "src" / "session" / "session_internal.h"
SESSION_SOURCE = REPO_ROOT / "components" / "service" / "src" / "session" / "session.c"
ADAPTER_SOURCE = REPO_ROOT / "components" / "service" / "src" / "session" / "session_adapters.c"


def extract_function(source: str, name: str) -> str:
    match = re.search(rf"esp_err_t\s+{name}\([^)]*\)\s*\{{", source)
    assert match is not None, f"missing function {name}"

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


def test_session_ducking_is_local_adapter_control() -> None:
    header = SESSION_HEADER.read_text(encoding="utf-8")
    internal = SESSION_INTERNAL.read_text(encoding="utf-8")
    session = SESSION_SOURCE.read_text(encoding="utf-8")
    adapter = ADAPTER_SOURCE.read_text(encoding="utf-8")
    public_api = extract_function(session, "session_set_output_ducking")
    adapter_api = extract_function(adapter, "session_adapter_set_output_ducking")

    assert "esp_err_t session_set_output_ducking(bool enabled);" in header
    assert "esp_err_t session_adapter_set_output_ducking(bool enabled)" in internal
    assert "SESSION_ADAPTER_OPTIONAL" in internal
    assert "session_adapter_set_output_ducking(enabled)" in public_api
    assert "ESP_LOGW(TAG" in public_api
    assert "protocol_build" not in public_api
    assert "session_send_json" not in public_api

    assert re.search(r"#define\s+SESSION_OUTPUT_MUTE_VOLUME\s+0", adapter)
    assert "SESSION_OUTPUT_DUCK_VOLUME" not in adapter
    assert "SESSION_TEST_BYPASS_AUDIO" in adapter_api
    assert "return ESP_OK;" in adapter_api
    assert "tts_player_set_volume(s_session_tts_player, target_volume)" in adapter_api
    assert "enabled ? SESSION_OUTPUT_MUTE_VOLUME : s_session_tts_base_volume" in adapter_api
    assert "s_session_output_ducking = enabled;" in adapter_api


def main() -> int:
    result = "FAIL"
    reason = ""
    try:
        test_session_ducking_is_local_adapter_control()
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
