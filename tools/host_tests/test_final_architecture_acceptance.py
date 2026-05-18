import pathlib
import unittest


REPO_ROOT = pathlib.Path(__file__).resolve().parents[2]


def read_text(path: str) -> str:
    return (REPO_ROOT / path).read_text(encoding="utf-8")


def source_text_under(*roots: str) -> str:
    chunks: list[str] = []
    for root in roots:
        for path in (REPO_ROOT / root).rglob("*"):
            if path.suffix in {".c", ".h"}:
                chunks.append(path.read_text(encoding="utf-8"))
    return "\n".join(chunks)


class FinalArchitectureAcceptanceTests(unittest.TestCase):
    def test_removed_compatibility_paths_do_not_exist_in_firmware(self) -> None:
        source = source_text_under("components", "main")

        for token in (
            "ai_service_record_and_submit_turn",
            "ai_service_record_hold_start",
            "ai_service_record_hold_stop",
            "AI_CMD_RECORD",
            "AUDIO_INPUT_OWNER_RECORDING",
            "app_page_manager_handle_key_button",
            "app_ui_get_network_snapshot",
            "app_ui_get_sensor_snapshot",
            "app_ui_get_time_snapshot",
            "app_chat_overlay_controller_error",
        ):
            self.assertNotIn(token, source)

    def test_old_bsp_external_chip_public_headers_are_gone(self) -> None:
        for path in (
            "components/bsp/include/shtc3.h",
            "components/bsp/include/pcf85063.h",
            "components/bsp/include/audio_codec.h",
        ):
            self.assertFalse((REPO_ROOT / path).exists(), path)

    def test_ui_and_ai_worker_boundaries_remain_private(self) -> None:
        ui_header = read_text("components/app_application/src/app_ui/app_ui.h")
        ai_header = read_text("components/service/include/ai_service.h")

        for token in (
            "network_service.h",
            "sensor_service.h",
            "time_service.h",
            "network_snapshot_t",
            "sensor_snapshot_t",
            "time_snapshot_t",
        ):
            self.assertNotIn(token, ui_header)

        self.assertNotIn("ai_service_worker", ai_header)

    def test_no_sensitive_cloud_credentials_in_firmware_sources(self) -> None:
        source = source_text_under("components", "main")

        for token in (
            "agent_session_key",
            "OPENAI_API_KEY",
            "api_key",
            "apiKey",
            "sk-",
        ):
            self.assertNotIn(token, source)


if __name__ == "__main__":
    unittest.main()
