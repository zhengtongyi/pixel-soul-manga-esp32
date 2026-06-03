#!/usr/bin/env python3
"""T01: Button response configuration keeps BOOT single-click latency bounded."""

from __future__ import annotations

import pathlib
import re
import sys


CASE_ID = "T01_BUTTON_LATENCY_CONFIG"
ROOT = pathlib.Path(__file__).resolve().parents[5]
SERVICE = ROOT / "components" / "service"


def require(condition: bool, reason: str) -> None:
    if not condition:
        raise AssertionError(reason)


def macro_value(source: str, name: str) -> int:
    match = re.search(rf"^\s*#define\s+{re.escape(name)}\s+(\d+)\s*$",
                      source,
                      re.MULTILINE)
    if not match:
        raise AssertionError(f"missing macro: {name}")
    return int(match.group(1))


def main() -> int:
    result = "FAIL"
    reason = ""
    try:
        config = (SERVICE / "include" / "service_config.h").read_text(encoding="utf-8")
        button_c = (SERVICE / "src" / "button" / "button_service.c").read_text(encoding="utf-8")
        button_h = (SERVICE / "include" / "button_service.h").read_text(encoding="utf-8")

        boot_double_ms = macro_value(config, "SERVICE_BUTTON_DOUBLE_CLICK_MS")
        key_short_ms = macro_value(config, "SERVICE_BUTTON_SHORT_PRESS_MS")

        require(boot_double_ms <= 200,
                "BOOT single click waits for the double-click window; keep it <= 200ms")
        require(key_short_ms <= 80,
                "KEY short press must stay responsive for game input")
        require("create_gpio_button(SERVICE_GPIO_BOOT_KEY,\n                             SERVICE_BUTTON_DOUBLE_CLICK_MS" in button_c,
                "BOOT must use the bounded double-click window for single/double click detection")
        require("create_gpio_button(SERVICE_GPIO_KEY,\n                                       SERVICE_BUTTON_SHORT_PRESS_MS" in button_c,
                "KEY must keep its shorter single-click window")
        require("BUTTON_ACTION_PRESS_DOWN" in button_h,
                "ButtonService must expose press-down for immediate KEY interrupt")
        require("BUTTON_PRESS_DOWN" in button_c and "key_press_down_cb" in button_c,
                "KEY must register BUTTON_PRESS_DOWN before waiting for single-click classification")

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
