#!/usr/bin/env python3
"""T05: AppModel projects App AI state into ASCII Info AI text."""

from __future__ import annotations

import pathlib
import sys


CASE_ID = "T05_APP_AI_MODEL_PROJECTION"
ROOT = pathlib.Path(__file__).resolve().parents[3]
APP = ROOT / "components" / "app_application"
VIEW_MODELS_H = APP / "include" / "app_view_models.h"
MODEL_H = APP / "src" / "app_model.h"
MODEL_C = APP / "src" / "app_model.c"


def require(condition: bool, reason: str) -> None:
    if not condition:
        raise AssertionError(reason)


def main() -> int:
    result = "FAIL"
    reason = ""
    try:
        view_models = VIEW_MODELS_H.read_text(encoding="utf-8")
        model_h = MODEL_H.read_text(encoding="utf-8")
        model_c = MODEL_C.read_text(encoding="utf-8")

        for token in (
            "APP_AI_STATE_IDLE",
            "APP_AI_STATE_WAKE_PROMPT",
            "APP_AI_STATE_LISTENING",
            "APP_AI_STATE_THINKING",
            "APP_AI_STATE_SPEAKING",
            "APP_AI_STATE_ERROR",
            "APP_AI_GATEWAY_UNKNOWN",
            "APP_AI_GATEWAY_CHECKING",
            "APP_AI_GATEWAY_ONLINE",
            "APP_AI_GATEWAY_OFFLINE",
            "APP_AI_TEXT_MAX_LEN",
            "app_ai_model_t",
        ):
            require(token in view_models, f"missing AI view model token: {token}")

        require("app_model_build_from_services_with_ai" in model_h,
                "missing AppModel AI-aware build API")
        require("const app_ai_model_t *ai" in model_h,
                "AppModel AI-aware build API must accept app_ai_model_t")
        require("app_model_build_from_services_with_ai(NULL, out)" in model_c,
                "plain AppModel build must delegate to AI-aware build with NULL")

        for text in (
            "Net Offline",
            "Ready",
            "Wake Prompt",
            "Listening",
            "Thinking",
            "Speaking",
            "Error",
            "Checking",
            "Gateway Offline",
            "Gateway Online",
        ):
            require(text in model_c, f"missing Info AI projection text: {text}")

        for text in (
            "等待网络连接",
            "检查AI服务",
            "AI服务未连接",
            "AI服务在线",
        ):
            require(text not in model_c, f"Info AI projection must be ASCII, found: {text}")

        require("info_ai_status_from_app_ai" in model_c,
                "missing network + app AI projection helper")
        require("build_info_model(network, &sd, &time, &audio, ai, &out->info)" in model_c,
                "Info model must receive App AI model")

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
