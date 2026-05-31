#!/usr/bin/env python3
"""T11: Session real adapters are compiled into the service component."""

from __future__ import annotations

import pathlib
import sys


CASE_ID = "T11_REAL_ADAPTERS_REGISTERED"
ROOT = pathlib.Path(__file__).resolve().parents[5]
CMAKE = ROOT / "components" / "service" / "CMakeLists.txt"
ADAPTER = ROOT / "components" / "service" / "src" / "session" / "session_adapters.c"


def require(condition: bool, reason: str) -> None:
    if not condition:
        raise AssertionError(reason)


def main() -> int:
    result = "FAIL"
    reason = ""
    try:
        require(ADAPTER.exists(), f"missing adapter implementation: {ADAPTER}")
        adapter = ADAPTER.read_text(encoding="utf-8")
        cmake = CMAKE.read_text(encoding="utf-8")
        require("session_adapter_send_json" in adapter, "missing session_adapter_send_json")
        require("websocket_task_send_json" in adapter, "adapter does not use WebSocketTask send API")
        require("session_adapter_enable_streaming" in adapter, "missing session_adapter_enable_streaming")
        require("sr_service_set_streaming" in adapter, "adapter does not use SRService streaming API")
        require('"src/session/session_adapters.c"' in cmake, "session_adapters.c is not registered in CMake")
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
