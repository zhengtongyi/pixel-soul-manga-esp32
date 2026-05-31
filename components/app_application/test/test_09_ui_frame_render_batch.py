#!/usr/bin/env python3
"""T09: Page switches render status, content, and footer in one LVGL batch."""

from __future__ import annotations

import pathlib
import re
import sys


CASE_ID = "T09_UI_FRAME_RENDER_BATCH"
ROOT = pathlib.Path(__file__).resolve().parents[3]
APP = ROOT / "components" / "app_application"


def require(condition: bool, reason: str) -> None:
    if not condition:
        raise AssertionError(reason)


def function_body(source: str, name: str) -> str:
    match = re.search(rf"\b(?:static\s+)?(?:void|esp_err_t)\s+{re.escape(name)}\s*\([^)]*\)\s*\{{",
                      source)
    if not match:
        raise AssertionError(f"missing function: {name}")

    start = match.end()
    depth = 1
    pos = start
    while pos < len(source) and depth:
        if source[pos] == "{":
            depth += 1
        elif source[pos] == "}":
            depth -= 1
        pos += 1
    if depth != 0:
        raise AssertionError(f"unterminated function: {name}")
    return source[start:pos - 1]


def main() -> int:
    result = "FAIL"
    reason = ""
    try:
        core_c = (APP / "src" / "app_core.c").read_text(encoding="utf-8")
        ui_h = (APP / "src" / "app_ui" / "app_ui.h").read_text(encoding="utf-8")
        ui_c = (APP / "src" / "app_ui" / "app_ui.c").read_text(encoding="utf-8")
        footer_h = (APP / "src" / "app_ui" / "app_footer_bar.h").read_text(encoding="utf-8")
        footer_c = (APP / "src" / "app_ui" / "app_footer_bar.c").read_text(encoding="utf-8")

        render_current_page = function_body(core_c, "render_current_page")
        require("app_ui_render_frame(" in ui_h,
                "AppUI must expose a batched frame render API")
        require("app_ui_render_frame(" in render_current_page,
                "AppCore page switches must use batched frame render")
        require("app_ui_render_status(" not in render_current_page,
                "Page switches must not render status with a separate lock")
        require("app_ui_render_page(" not in render_current_page,
                "Page switches must not render page content with a separate lock")
        require("app_ui_render_footer(" not in render_current_page,
                "Page switches must not render footer with a separate lock")

        frame_body = function_body(ui_c, "app_ui_render_frame")
        require(frame_body.count("display_lock(DISPLAY_LOCK_TIMEOUT_MS)") == 1,
                "app_ui_render_frame must take the LVGL lock exactly once")
        require("ui_update_status(" in frame_body,
                "batched frame render must update the status bar")
        require("ui_render_page_unlocked(" in frame_body,
                "batched frame render must update page content without re-locking")
        require("app_footer_bar_render_model_unlocked(" in frame_body,
                "batched frame render must update footer without re-locking")

        require("app_footer_bar_render_model_unlocked" in footer_h,
                "Footer must expose an unlocked render path for AppUI batching")
        footer_unlocked = function_body(footer_c, "app_footer_bar_render_model_unlocked")
        require("display_lock(" not in footer_unlocked,
                "unlocked footer render must not take the LVGL lock")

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
