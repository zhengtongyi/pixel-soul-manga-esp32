#!/usr/bin/env python3
"""T15: AI reply footer replaces text directly without transition animation."""

from __future__ import annotations

import pathlib
import sys


CASE_ID = "T15_FOOTER_REPLY_DIRECT_REPLACE"
ROOT = pathlib.Path(__file__).resolve().parents[3]
FOOTER_H = ROOT / "components" / "app_application" / "src" / "app_ui" / "app_footer_bar.h"
FOOTER_C = ROOT / "components" / "app_application" / "src" / "app_ui" / "app_footer_bar.c"
UI_H = ROOT / "components" / "app_application" / "src" / "app_ui" / "app_ui.h"
UI_C = ROOT / "components" / "app_application" / "src" / "app_ui" / "app_ui.c"
CORE_C = ROOT / "components" / "app_application" / "src" / "app_core.c"


def require(condition: bool, reason: str) -> None:
    if not condition:
        raise AssertionError(reason)


def main() -> int:
    result = "FAIL"
    reason = ""
    try:
        footer_h = FOOTER_H.read_text(encoding="utf-8")
        footer_c = FOOTER_C.read_text(encoding="utf-8")
        ui_h = UI_H.read_text(encoding="utf-8")
        ui_c = UI_C.read_text(encoding="utf-8")
        core_c = CORE_C.read_text(encoding="utf-8")

        for token in (
            "FOOTER_REPLY_TRANSITION_MS",
            "reply_old_label",
            "reply_new_label",
            "reply_transition_pending",
            "reply_transition_due_ms",
            "app_footer_bar_transition_due",
            "app_footer_bar_poll_transition_unlocked",
            "lv_obj_set_y(s_footer.reply_old_label",
            "lv_obj_set_y(s_footer.reply_new_label",
            "lv_anim",
        ):
            require(token not in footer_c and token not in footer_h,
                    f"footer reply must not use transition token: {token}")

        require("lv_obj_t *reply_label;" in footer_c,
                "footer reply should keep a single label")
        require("strcmp(s_footer.text_buf, text) == 0" in footer_c,
                "same reply text must skip rendering")
        require("lv_label_set_text(s_footer.reply_label, s_footer.text_buf)" in footer_c,
                "reply text must be replaced directly")
        require("void app_ui_poll(void);" not in ui_h,
                "App UI must not expose a transition poll hook")
        require("app_footer_bar_poll_transition_unlocked" not in ui_c,
                "App UI must not poll footer transitions")
        require("app_ui_poll();" not in core_c,
                "AppCore idle poll must not advance footer transitions")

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
