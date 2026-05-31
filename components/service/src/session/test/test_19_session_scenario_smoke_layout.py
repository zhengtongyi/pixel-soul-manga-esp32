#!/usr/bin/env python3
"""T19: Session-only smoke has a fixed runner and mock server layout."""

from __future__ import annotations

import pathlib
import sys


CASE_ID = "T19_SESSION_SCENARIO_SMOKE_LAYOUT"
ROOT = pathlib.Path(__file__).resolve().parents[5]
MOCK = ROOT / "tools" / "session_scenario_mock_server.py"
RUNNER = ROOT / "components" / "service" / "src" / "session" / "test" / "smoke" / "test_session_scenario.c"
README = ROOT / "components" / "service" / "src" / "session" / "test" / "smoke" / "README.md"
TEST_H = ROOT / "components" / "test" / "include" / "test.h"
APP_MAIN = ROOT / "main" / "app_main.c"
MAIN_CMAKE = ROOT / "main" / "CMakeLists.txt"
TEST_CMAKE = ROOT / "components" / "test" / "CMakeLists.txt"
SERVICE_CMAKE = ROOT / "components" / "service" / "CMakeLists.txt"
GITIGNORE = ROOT / ".gitignore"


def require(condition: bool, reason: str) -> None:
    if not condition:
        raise AssertionError(reason)


def main() -> int:
    result = "FAIL"
    reason = ""
    try:
        require(MOCK.exists(), f"missing mock server: {MOCK}")
        require(RUNNER.exists(), f"missing device runner: {RUNNER}")
        require(README.exists(), f"missing smoke README: {README}")

        mock = MOCK.read_text(encoding="utf-8")
        runner = RUNNER.read_text(encoding="utf-8")
        test_h = TEST_H.read_text(encoding="utf-8")
        app_main = APP_MAIN.read_text(encoding="utf-8")
        main_cmake = MAIN_CMAKE.read_text(encoding="utf-8")
        test_cmake = TEST_CMAKE.read_text(encoding="utf-8")
        service_cmake = SERVICE_CMAKE.read_text(encoding="utf-8")
        gitignore = GITIGNORE.read_text(encoding="utf-8")

        require("TEST_SESSION_SCENARIO_ENABLED" in test_h, "missing smoke macro in test.h")
        require("test_run_session_scenario" in test_h, "missing smoke prototype in test.h")
        require("test_run_session_scenario();" in app_main, "app_main does not call Session scenario runner")
        require("../service/src/session/test/smoke/test_session_scenario.c" in test_cmake, "smoke runner is not registered in test CMake")
        require("TEST_SESSION_SCENARIO_ENABLED" in main_cmake, "main CMake does not propagate smoke macro")
        require("TEST_SESSION_SCENARIO_ENABLED" in test_cmake, "test CMake does not propagate smoke macro")
        require("TEST_SESSION_SCENARIO_ENABLED" in service_cmake, "service CMake does not propagate smoke macro")
        require("session_scenario_mock_server.py" in str(MOCK), "mock server must stay under tools/")
        require("SESSION_SCENARIO" in runner, "runner does not emit SESSION_SCENARIO logs")
        require("TEST_SESSION_SCENARIO: PASS" in runner, "runner does not emit final PASS log")
        require("binary_before_wake" in mock, "mock server does not enforce strict wake gate")
        require("!tools/session_scenario_mock_server.py" in gitignore, "mock server is still hidden by tools/* ignore rule")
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
