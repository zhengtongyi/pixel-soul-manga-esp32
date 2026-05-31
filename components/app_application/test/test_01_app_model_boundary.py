#!/usr/bin/env python3
"""T01: AppModel is the pure Service snapshot -> ViewModel projection layer."""

from __future__ import annotations

import pathlib
import sys


CASE_ID = "T01_APP_MODEL_BOUNDARY"
ROOT = pathlib.Path(__file__).resolve().parents[3]
APP = ROOT / "components" / "app_application"
MODEL_H = APP / "src" / "app_model.h"
MODEL_C = APP / "src" / "app_model.c"
CMAKE = APP / "CMakeLists.txt"


def require(condition: bool, reason: str) -> None:
    if not condition:
        raise AssertionError(reason)


def main() -> int:
    result = "FAIL"
    reason = ""
    try:
        require(MODEL_H.exists(), f"missing internal header: {MODEL_H}")
        require(MODEL_C.exists(), f"missing model source: {MODEL_C}")

        header = MODEL_H.read_text(encoding="utf-8")
        source = MODEL_C.read_text(encoding="utf-8")
        cmake = CMAKE.read_text(encoding="utf-8")

        require("app_model_snapshot_t" in header, "missing app_model_snapshot_t")
        require("app_model_build_from_services" in header, "missing app_model_build_from_services API")
        require("app_model_network_ready" in header, "missing app_model_network_ready API")
        require('"src/app_model.c"' in cmake, "app_model.c is not registered in CMake")
        require('"src"' in cmake, "component src include dir is required for app_model.h")

        forbidden = (
            "app_ui_",
            "app_" "page_manager_",
            "time_service_on_network_",
            "time_service_refresh_snapshot",
            "network_service_reset_credentials",
            "network_service_start_provisioning",
        )
        for token in forbidden:
            require(token not in source, f"app_model.c must not call {token}")

        allowed_snapshots = (
            "sensor_service_get_snapshot",
            "time_service_get_snapshot",
            "audio_service_get_snapshot",
            "sd_service_get_snapshot",
            "network_service_get_snapshot",
        )
        for token in allowed_snapshots:
            require(token in source, f"app_model.c missing snapshot read: {token}")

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
