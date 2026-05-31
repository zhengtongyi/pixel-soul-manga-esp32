#!/usr/bin/env python3
"""T01: RLCD full-screen transfer is emitted only on the last LVGL flush chunk."""

from __future__ import annotations

import pathlib
import re
import sys


CASE_ID = "T01_DISPLAY_FLUSH_LAST"
ROOT = pathlib.Path(__file__).resolve().parents[3]
DISPLAY = ROOT / "components" / "display"


def require(condition: bool, reason: str) -> None:
    if not condition:
        raise AssertionError(reason)


def main() -> int:
    result = "FAIL"
    reason = ""
    try:
        service = (DISPLAY / "src" / "display_service.cpp").read_text(encoding="utf-8")
        config = (DISPLAY / "include" / "display_config.h").read_text(encoding="utf-8")
        lvgl_bsp = (DISPLAY / "lvgl_bsp.h").read_text(encoding="utf-8")

        require("DISPLAY_UI_PERF_LOG_ENABLED" in config,
                "display perf logging macro must exist and default off")
        require("lv_display_flush_is_last(display)" in service,
                "flush callback must check whether this is the last LVGL flush chunk")
        require("if (lv_display_flush_is_last(display))" in service,
                "RLCD_Display must be guarded by lv_display_flush_is_last(display)")
        require(service.count("s_display->RLCD_Display();") == 1,
                "flush callback should contain exactly one RLCD_Display call")
        require("lv_display_flush_ready(display);" in service,
                "flush callback must always release the LVGL render buffer")
        match = re.search(r"^\s*#define\s+LVGL_TASK_MIN_DELAY_MS\s+(\d+)\s*$",
                          lvgl_bsp,
                          re.MULTILINE)
        require(match is not None, "LVGL_TASK_MIN_DELAY_MS must be explicitly configured")
        require(int(match.group(1)) <= 20,
                "LVGL task minimum delay must stay <= 20ms for button-driven UI response")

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
