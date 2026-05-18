import pathlib
import unittest


REPO_ROOT = pathlib.Path(__file__).resolve().parents[2]


def read_text(path: str) -> str:
    return (REPO_ROOT / path).read_text(encoding="utf-8")


class AiServiceWorkerArchitectureTests(unittest.TestCase):
    def test_public_ai_service_is_controller_not_io_worker(self) -> None:
        controller = read_text("components/service/src/ai/ai_service.c")

        for token in (
            '#include "audio_service.h"',
            '#include "network_service.h"',
            "ws_client_recv_next",
            "ws_client_send_audio_turn",
            "audio_service_write_output",
            "audio_service_start_output",
        ):
            self.assertNotIn(token, controller)

        self.assertIn("ai_service_ctx_t s_ai", controller)
        self.assertIn("ai_service_worker_task", controller)
        self.assertIn("post_command", controller)

    def test_worker_owns_cloud_and_playback_io(self) -> None:
        worker = read_text("components/service/src/ai/ai_service_worker.c")
        cmake = read_text("components/service/CMakeLists.txt")

        for token in (
            '#include "audio_service.h"',
            '#include "network_service.h"',
            "ws_client_recv_next",
            "ws_client_send_audio_turn",
            "audio_service_write_output",
            "connect_hello_with_retries",
            "reconnect_to_listening",
        ):
            self.assertIn(token, worker)

        self.assertIn('"src/ai/ai_service_worker.c"', cmake)

    def test_worker_does_not_own_public_snapshot_or_events(self) -> None:
        controller = read_text("components/service/src/ai/ai_service.c")
        worker = read_text("components/service/src/ai/ai_service_worker.c")

        for token in (
            "s_ai.snapshot",
            "s_ai.generation",
            "ai_service_notify_event",
        ):
            self.assertNotIn(token, worker)

        for token in (
            "ai_service_begin_activate",
            "ai_service_update_audio_chunk",
            "ai_service_publish_audio_reply",
            "ai_service_can_report_flow_error",
        ):
            self.assertIn(token, controller)

    def test_private_worker_boundary_is_not_public_api(self) -> None:
        public_header = read_text("components/service/include/ai_service.h")
        private_header = read_text("components/service/src/ai/ai_service_worker.h")

        self.assertNotIn("ai_service_worker", public_header)
        self.assertIn("extern ai_service_ctx_t s_ai", private_header)
        self.assertIn("ai_service_worker_handle_command", private_header)

    def test_thinking_timeout_has_product_upper_bound(self) -> None:
        public_header = read_text("components/service/include/ai_service.h")
        controller = read_text("components/service/src/ai/ai_service.c")

        self.assertIn("#define AI_SERVICE_MAX_THINKING_TIMEOUT_MS     120000U", public_header)
        self.assertIn("resolve_thinking_timeout_ms", controller)
        self.assertIn("configured_ms > AI_SERVICE_MAX_THINKING_TIMEOUT_MS", controller)
        self.assertIn("return AI_SERVICE_MAX_THINKING_TIMEOUT_MS;", controller)


if __name__ == "__main__":
    unittest.main()
