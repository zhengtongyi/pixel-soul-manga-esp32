import pathlib
import re
import unittest


REPO_ROOT = pathlib.Path(__file__).resolve().parents[2]


def read_text(path: str) -> str:
    return (REPO_ROOT / path).read_text(encoding="utf-8")


def function_body(source: str, name: str) -> str:
    match = re.search(rf"(?:static\s+)?[\w\s\*]+ {name}\([^)]*\)\s*\{{", source)
    if match is None:
        raise AssertionError(f"missing function {name}")

    depth = 0
    for index in range(match.end() - 1, len(source)):
        char = source[index]
        if char == "{":
            depth += 1
        elif char == "}":
            depth -= 1
            if depth == 0:
                return source[match.start():index + 1]

    raise AssertionError(f"unterminated function {name}")


class AppFlowArchitectureTests(unittest.TestCase):
    REMOVED_PCM_TURN_API = "ai_service_" "submit_pcm_turn"

    def test_app_core_dispatches_to_flows_not_business_details(self) -> None:
        source = read_text("components/app_application/src/app_core.c")

        for token in (
            "network_service_reset_credentials",
            "network_service_start_provisioning",
            self.REMOVED_PCM_TURN_API,
            "sr_service_",
            "app_page_manager_handle_key_button",
            "app_chat_overlay_controller_show_error",
            "app_chat_overlay_controller_show_idle",
        ):
            self.assertNotIn(token, source)

        for token in (
            "app_input_policy_handle_button",
            "app_ai_flow_handle_event",
            "app_data_flow_handle_event",
            "app_page_manager_next_page",
            "app_page_manager_go_home",
        ):
            self.assertIn(token, source)

    def test_flow_files_keep_separate_responsibilities(self) -> None:
        input_policy = read_text("components/app_application/src/app_flow/app_input_policy.c")
        ai_flow = read_text("components/app_application/src/app_flow/app_ai_flow.c")
        data_flow = read_text("components/app_application/src/app_flow/app_data_flow.c")

        self.assertIn("handle_boot_button", input_policy)
        self.assertIn("handle_key_button", input_policy)
        self.assertIn("app_page_manager_next_page()", input_policy)
        self.assertIn("app_page_manager_go_home()", input_policy)
        self.assertIn("app_game_flow_handle_key_button(action)", input_policy)
        self.assertNotIn(self.REMOVED_PCM_TURN_API, input_policy)
        self.assertNotIn("sr_service_", input_policy)

        self.assertIn("ai_service_set_enabled(true)", ai_flow)
        self.assertIn("ai_service_set_enabled(false)", ai_flow)
        self.assertNotIn("sr_service_", ai_flow)
        self.assertIn("app_ui_set_footer_model", ai_flow)
        self.assertNotIn("app_chat_overlay_controller_", ai_flow)

        self.assertIn("sensor_service_get_snapshot", data_flow)
        self.assertIn("time_service_get_snapshot", data_flow)
        self.assertIn("network_service_get_snapshot", data_flow)
        self.assertIn("ai_service_get_snapshot", data_flow)
        self.assertNotIn("sr_service_get_snapshot", data_flow)
        self.assertNotIn('#include "sr_service.h"', data_flow)
        self.assertIn("audio_service_get_snapshot", data_flow)

    def test_boot_long_press_toggles_ai_via_ai_flow_only(self) -> None:
        input_policy = read_text("components/app_application/src/app_flow/app_input_policy.c")
        boot_body = function_body(input_policy, "handle_boot_button")

        self.assertIn("app_ai_flow_is_active()", boot_body)
        self.assertIn("app_ai_flow_deactivate()", boot_body)
        self.assertIn("app_ai_flow_activate()", boot_body)
        self.assertNotIn("ai_service_get_snapshot", boot_body)
        self.assertNotIn("AI_SERVICE_STATE_IDLE", boot_body)
        self.assertNotIn("ai_service_deactivate", input_policy)
        self.assertNotIn("audio_service_stop_output", input_policy)
        self.assertNotIn('#include "audio_service.h"', input_policy)

    def test_auto_test_boot_injector_uses_product_button_path(self) -> None:
        source = read_text("components/app_application/src/app_test_boot_injector.c")

        self.assertIn("AI_SESSION_AUTO_TEST_ENABLED", source)
        self.assertIn("APP_EVENT_BUTTON", source)
        self.assertIn("BUTTON_ID_BOOT", source)
        self.assertIn("BUTTON_ACTION_LONG_PRESS", source)
        self.assertIn("app_event_bus_post", source)
        self.assertNotIn("app_ai_flow_activate", source)
        self.assertNotIn("ai_service_set_enabled", source)
        self.assertNotIn("ws_client_", source)

    def test_ai_deactivate_flow_does_not_own_audio_output(self) -> None:
        ai_flow = read_text("components/app_application/src/app_flow/app_ai_flow.c")
        deactivate_body = function_body(ai_flow, "app_ai_flow_deactivate")

        self.assertIn("ai_service_set_enabled(false)", deactivate_body)
        self.assertNotIn("sr_service_", deactivate_body)
        self.assertIn("show_footer_page_hints()", deactivate_body)
        self.assertNotIn("audio_service_stop_output", ai_flow)
        self.assertNotIn("ws_client_", ai_flow)

    def test_app_flow_does_not_consume_sr_events(self) -> None:
        ai_flow = read_text("components/app_application/src/app_flow/app_ai_flow.c")
        handle_body = function_body(ai_flow, "app_ai_flow_handle_event")

        self.assertIn("static bool s_app_ai_active;", ai_flow)
        self.assertNotIn("app_ai_flow_on_sr_service_event", ai_flow)
        self.assertNotIn("case APP_EVENT_AI_WAKE_WORD:", handle_body)
        self.assertNotIn("ai_service_start_session()", handle_body)


if __name__ == "__main__":
    unittest.main()
