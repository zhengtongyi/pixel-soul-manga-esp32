import pathlib
import unittest


REPO_ROOT = pathlib.Path(__file__).resolve().parents[2]


def read_text(path: str) -> str:
    return (REPO_ROOT / path).read_text(encoding="utf-8")


class AppFlowArchitectureTests(unittest.TestCase):
    def test_app_core_dispatches_to_flows_not_business_details(self) -> None:
        source = read_text("components/app_application/src/app_core.c")

        for token in (
            "network_service_reset_credentials",
            "network_service_start_provisioning",
            "ai_service_submit_pcm_turn",
            "sr_service_take_turn_audio",
            "app_page_manager_next_page",
            "app_page_manager_handle_key_button",
            "app_chat_overlay_controller_show_error",
            "app_chat_overlay_controller_show_idle",
        ):
            self.assertNotIn(token, source)

        for token in (
            "app_input_policy_handle_button",
            "app_ai_flow_handle_event",
            "app_data_flow_handle_event",
            "app_nav_flow_next_page",
            "app_nav_flow_go_home",
        ):
            self.assertIn(token, source)

    def test_flow_files_keep_separate_responsibilities(self) -> None:
        input_policy = read_text("components/app_application/src/app_flow/app_input_policy.c")
        ai_flow = read_text("components/app_application/src/app_flow/app_ai_flow.c")
        data_flow = read_text("components/app_application/src/app_flow/app_data_flow.c")
        nav_flow = read_text("components/app_application/src/app_flow/app_nav_flow.c")

        self.assertIn("handle_boot_button", input_policy)
        self.assertIn("handle_key_button", input_policy)
        self.assertIn("app_nav_flow_handle_key_button(action)", input_policy)
        self.assertNotIn("ai_service_submit_pcm_turn", input_policy)
        self.assertNotIn("sr_service_take_turn_audio", input_policy)

        self.assertIn("sr_service_take_turn_audio", ai_flow)
        self.assertIn("ai_service_submit_pcm_turn", ai_flow)
        self.assertIn("sr_service_set_playback_active", ai_flow)
        self.assertIn("app_ui_set_footer_model", ai_flow)
        self.assertNotIn("app_chat_overlay_controller_", ai_flow)

        self.assertIn("sensor_service_get_snapshot", data_flow)
        self.assertIn("time_service_get_snapshot", data_flow)
        self.assertIn("network_service_get_snapshot", data_flow)
        self.assertIn("ai_service_get_snapshot", data_flow)
        self.assertIn("sr_service_get_snapshot", data_flow)
        self.assertIn("audio_service_get_snapshot", data_flow)

        self.assertIn("app_page_manager_next_page", nav_flow)
        self.assertIn("app_page_manager_go_home", nav_flow)
        self.assertIn("app_game_flow_handle_key_button", nav_flow)


if __name__ == "__main__":
    unittest.main()
