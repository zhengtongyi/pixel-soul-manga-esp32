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

    def test_recv_watchdog_timeout_has_product_upper_bound(self) -> None:
        public_header = read_text("components/service/include/ai_service.h")
        controller = read_text("components/service/src/ai/ai_service.c")
        worker = read_text("components/service/src/ai/ai_service_worker.c")

        self.assertIn("#define AI_SERVICE_DEFAULT_RECV_WATCHDOG_TIMEOUT_MS 45000U", public_header)
        self.assertIn("#define AI_SERVICE_MAX_RECV_WATCHDOG_TIMEOUT_MS     120000U", public_header)
        self.assertIn("resolve_recv_watchdog_timeout_ms", controller)
        self.assertIn("configured_ms > AI_SERVICE_MAX_RECV_WATCHDOG_TIMEOUT_MS", controller)
        self.assertIn("return AI_SERVICE_MAX_RECV_WATCHDOG_TIMEOUT_MS;", controller)
        self.assertIn("ws_client_recv_next_timeout", worker)
        self.assertIn("AI_SERVICE_RECV_POLL_TIMEOUT_MS", worker)
        self.assertIn("AI_SERVICE_RECV_WATCHDOG_REASON", worker)
        self.assertNotIn("send_current_audio_turn_and_wait", worker)

    def test_deactivate_is_local_idle_and_worker_owned_cleanup(self) -> None:
        controller = read_text("components/service/src/ai/ai_service.c")
        worker = read_text("components/service/src/ai/ai_service_worker.c")

        self.assertIn("esp_err_t ai_service_deactivate(void)", controller)
        self.assertIn("esp_err_t ret = ai_service_end();", controller)
        self.assertIn("ai_service_begin_cancel();", controller)
        self.assertIn("ai_service_clear_turn_reply();", controller)
        self.assertIn(
            'ai_service_set_state(AI_SERVICE_STATE_IDLE, false, ESP_OK, "", AI_SERVICE_EVENT_DONE);',
            controller,
        )

        self.assertIn("static void stop_audio_playback_best_effort(void)", worker)
        self.assertIn("audio_service_stop_output(&s_playback_token)", worker)
        self.assertIn("static void handle_end_with_reason(const char *reason)", worker)
        self.assertIn("stop_audio_playback_best_effort();", worker)
        self.assertIn("ws_client_end_session(s_ai.client, session_id, reason)", worker)
        self.assertIn("ai_service_cleanup_runtime();", worker)


if __name__ == "__main__":
    unittest.main()
