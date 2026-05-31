#!/usr/bin/env python3
"""T08: AppUI avoids unchanged status updates and same-page content rebuilds."""

from __future__ import annotations

import pathlib
import sys


CASE_ID = "T08_UI_REFRESH_EFFICIENCY"
ROOT = pathlib.Path(__file__).resolve().parents[3]
APP = ROOT / "components" / "app_application"


def require(condition: bool, reason: str) -> None:
    if not condition:
        raise AssertionError(reason)


def main() -> int:
    result = "FAIL"
    reason = ""
    try:
        ui_c = (APP / "src" / "app_ui" / "app_ui.c").read_text(encoding="utf-8")
        home_h = (APP / "src" / "app_ui" / "home" / "app_home_page.h").read_text(encoding="utf-8")
        home_c = (APP / "src" / "app_ui" / "home" / "app_home_page.c").read_text(encoding="utf-8")

        require("ui_set_label_text_if_changed" in ui_c,
                "status labels must skip lv_label_set_text when text is unchanged")
        require("last_status" in ui_c,
                "AppUI must cache the last rendered status model")
        require("current_page" in ui_c and "page_rendered" in ui_c,
                "AppUI must track whether the current page is already rendered")
        require("const bool page_changed" in ui_c,
                "AppUI must distinguish page switch from same-page update")
        require("app_home_page_update(" in ui_c,
                "same-page Home refresh must use an update path")
        require("void app_home_page_update" in home_h,
                "Home page update API must be declared")
        require("void app_home_page_update" in home_c,
                "Home page update API must be implemented")
        require("lv_obj_clean(s_ui.content);" in ui_c,
                "page switch may still rebuild content")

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
