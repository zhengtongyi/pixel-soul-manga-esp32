#!/usr/bin/env python3
"""T03: AppUI renders caller-owned view models and owns no business cache."""

from __future__ import annotations

import pathlib
import sys


CASE_ID = "T03_APP_UI_RENDER_ONLY"
ROOT = pathlib.Path(__file__).resolve().parents[3]
APP = ROOT / "components" / "app_application"
UI_H = APP / "src" / "app_ui" / "app_ui.h"
UI_C = APP / "src" / "app_ui" / "app_ui.c"


def require(condition: bool, reason: str) -> None:
    if not condition:
        raise AssertionError(reason)


def main() -> int:
    result = "FAIL"
    reason = ""
    try:
        header = UI_H.read_text(encoding="utf-8")
        source = UI_C.read_text(encoding="utf-8")

        required_api = (
            "app_ui_render_frame",
            "app_ui_render_status",
            "app_ui_render_page",
            "app_ui_render_footer",
            "app_ui_update_game",
            "app_ui_show_game_hit_feedback",
        )
        for token in required_api:
            require(token in header, f"missing render API: {token}")
            require(token in source, f"missing render implementation: {token}")

        removed_api = (
            "app_ui_show_page",
            "app_ui_refresh_status_bar",
            "app_ui_set_status_model",
            "app_ui_set_home_model",
            "app_ui_set_info_model",
            "app_ui_set_game_model",
            "app_ui_set_footer_model",
            "app_ui_game_show_hit_feedback",
        )
        for token in removed_api:
            require(token not in header, f"old UI API still public: {token}")
            require(token not in source, f"old UI implementation still present: {token}")

        forbidden_cache = (
            "static app_status_model_t",
            "static app_home_model_t",
            "static app_info_model_t",
            "static app_game_model_t",
            "static app_footer_model_t",
        )
        for token in forbidden_cache:
            require(token not in source, f"UI still owns business cache: {token}")

        forbidden_services = (
            "sensor_service",
            "time_service",
            "audio_service",
            "sd_service",
            "network_service",
        )
        for token in forbidden_services:
            require(token not in source, f"UI must not read service state: {token}")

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
