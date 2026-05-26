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


class UiProjectionArchitectureTests(unittest.TestCase):
    def test_ui_public_api_uses_view_models_not_service_snapshots(self) -> None:
        ui_header = read_text("components/app_application/src/app_ui/app_ui.h")
        view_models = read_text("components/app_application/include/app_view_models.h")

        for token in (
            "network_service.h",
            "sensor_service.h",
            "time_service.h",
            "network_snapshot_t",
            "sensor_snapshot_t",
            "time_snapshot_t",
            "app_ui_get_network_snapshot",
            "app_ui_get_sensor_snapshot",
            "app_ui_get_time_snapshot",
        ):
            self.assertNotIn(token, ui_header)

        for token in (
            "app_status_model_t",
            "app_home_model_t",
            "app_info_model_t",
            "app_game_model_t",
            "app_footer_model_t",
        ):
            self.assertIn(token, view_models)
            self.assertIn(token, ui_header)

    def test_page_ui_does_not_read_service_snapshots(self) -> None:
        for path in (
            "components/app_application/src/app_ui/app_ui.c",
            "components/app_application/src/app_ui/home/app_home_event.c",
            "components/app_application/src/app_ui/info/app_info_event.c",
            "components/app_application/src/app_ui/game/app_game_event.c",
        ):
            source = read_text(path)
            for token in (
                "network_snapshot_t",
                "sensor_snapshot_t",
                "time_snapshot_t",
                "app_ui_get_network_snapshot",
                "app_ui_get_sensor_snapshot",
                "app_ui_get_time_snapshot",
                "network_service.h",
                "sensor_service.h",
                "time_service.h",
            ):
                self.assertNotIn(token, source, path)

    def test_data_and_game_flows_own_projection_state(self) -> None:
        data_flow = read_text("components/app_application/src/app_flow/app_data_flow.c")
        game_flow = read_text("components/app_application/src/app_flow/app_game_flow.c")
        page_manager = read_text("components/app_application/src/app_page_manager.c")

        for token in (
            "sensor_service_get_snapshot",
            "time_service_get_snapshot",
            "network_service_get_snapshot",
            "ai_service_get_snapshot",
            "audio_service_get_snapshot",
            "app_ui_set_status_model",
            "app_ui_set_home_model",
            "app_ui_set_info_model",
        ):
            self.assertIn(token, data_flow)
        self.assertNotIn("sr_service_get_snapshot", data_flow)

        self.assertIn("app_ui_set_game_model", game_flow)
        self.assertIn("merit_count", game_flow)
        self.assertNotIn("BUTTON_ACTION_", page_manager)
        self.assertNotIn("app_ui_game", page_manager)

    def test_ai_flow_projects_footer_model(self) -> None:
        ai_flow = read_text("components/app_application/src/app_flow/app_ai_flow.c")
        footer_bar = read_text("components/app_application/src/app_ui/app_footer_bar.c")
        app_cmake = read_text("components/app_application/CMakeLists.txt")

        self.assertIn("app_footer_model_t", ai_flow)
        self.assertIn("app_ui_set_footer_model", ai_flow)
        self.assertNotIn("app_chat_overlay_controller_", ai_flow)
        self.assertNotIn("app_chat_overlay_event.c", app_cmake)
        self.assertNotIn('show_footer_status("Speaking..."', ai_flow)
        self.assertNotIn('"AI: %.*s"', footer_bar)

    def test_page_switch_does_not_override_active_ai_footer(self) -> None:
        page_manager = read_text("components/app_application/src/app_page_manager.c")
        footer_bar = read_text("components/app_application/src/app_ui/app_footer_bar.c")

        switch_body = function_body(page_manager, "switch_to_page")
        refresh_body = function_body(page_manager, "app_page_manager_refresh")
        footer_set_page_body = function_body(footer_bar, "app_footer_bar_set_page")

        self.assertIn("app_ui_show_page(page)", switch_body)
        self.assertIn("app_footer_bar_set_page(page)", switch_body)
        self.assertIn("app_ui_show_page(s_current_page)", refresh_body)
        self.assertNotIn("app_footer_bar_set_page", refresh_body)

        self.assertIn("s_footer.current_page = page", footer_set_page_body)
        self.assertIn("s_footer.mode != FOOTER_MODE_DEFAULT", footer_set_page_body)
        self.assertIn("return;", footer_set_page_body)
        self.assertIn("footer_render_default_locked", footer_set_page_body)

    def test_info_model_includes_runtime_ai_mic_status(self) -> None:
        view_models = read_text("components/app_application/include/app_view_models.h")
        info_page = read_text("components/app_application/src/app_ui/info/app_info_page.c")
        data_flow = read_text("components/app_application/src/app_flow/app_data_flow.c")

        for token in ("ai_text", "time_text", "mic_text"):
            self.assertIn(token, view_models)
            self.assertIn(token, info_page)

        for token in ("info_ai_state_text", "build_mic_text"):
            self.assertIn(token, data_flow)
        self.assertNotIn('#include "sr_service.h"', data_flow)


if __name__ == "__main__":
    unittest.main()
