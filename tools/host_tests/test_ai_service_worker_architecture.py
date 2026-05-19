import pathlib
import unittest


REPO_ROOT = pathlib.Path(__file__).resolve().parents[2]


def read_text(path: str) -> str:
    return (REPO_ROOT / path).read_text(encoding="utf-8")


def function_body(source: str, name: str) -> str:
    marker = f"{name}("
    search_from = 0
    while True:
        start = source.find(marker, search_from)
        if start < 0:
            raise AssertionError(f"function {name} not found")

        brace = source.find("{", start)
        if brace < 0:
            raise AssertionError(f"function {name} has no body")

        semicolon = source.find(";", start, brace)
        if semicolon < 0:
            break
        search_from = semicolon + 1

    depth = 0
    for index in range(brace, len(source)):
        char = source[index]
        if char == "{":
            depth += 1
        elif char == "}":
            depth -= 1
            if depth == 0:
                return source[brace:index + 1]

    raise AssertionError(f"function {name} body is incomplete")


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
        self.assertIn("ai_service_on_sr_event", controller)
        self.assertIn("sr_service_start(&sr_config, ai_service_on_sr_event, NULL)", controller)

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
            "handle_sr_event",
            "sr_service_take_speech_end_audio",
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
            "ai_service_begin_session",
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

    def test_enabled_gate_uses_task_notify_and_worker_owned_cleanup(self) -> None:
        controller = read_text("components/service/src/ai/ai_service.c")
        worker = read_text("components/service/src/ai/ai_service_worker.c")
        header = read_text("components/service/include/ai_service.h")

        self.assertIn("esp_err_t ai_service_set_enabled(bool enabled)", header)
        self.assertIn("esp_err_t ai_service_start_session(void)", header)
        self.assertIn("sr_service_set_active(true)", controller)
        self.assertIn("sr_service_set_active(false)", controller)
        self.assertIn("s_ai.run_enabled = enabled;", controller)
        self.assertIn("xTaskNotifyGive(s_ai.worker)", controller)
        self.assertIn("wait_until_worker_enabled", worker)
        self.assertIn("ulTaskNotifyTake(pdTRUE, portMAX_DELAY)", worker)

        self.assertIn("static void stop_audio_playback_best_effort(void)", worker)
        self.assertIn("audio_service_stop_output(&s_playback_token)", worker)
        self.assertIn("static void handle_worker_disabled(void)", worker)
        disabled_body = function_body(worker, "handle_worker_disabled")
        self.assertIn("drain_pending_commands();", disabled_body)
        self.assertIn("stop_audio_playback_best_effort();", disabled_body)
        self.assertIn('ws_client_end_session(s_ai.client, session_id, "app_disabled")', disabled_body)
        self.assertIn("ai_service_cleanup_runtime();", disabled_body)

    def test_listening_setter_is_atomic_and_drains_are_explicit(self) -> None:
        controller = read_text("components/service/src/ai/ai_service.c")
        worker = read_text("components/service/src/ai/ai_service_worker.c")

        listening_body = function_body(controller, "ai_service_set_listening_state")
        self.assertNotIn("ai_service_drain_pending_sr_events", listening_body)
        self.assertIn("AI_SERVICE_STATE_LISTENING", listening_body)
        self.assertIn("AI_SERVICE_EVENT_LISTENING", listening_body)

        for function in (
            "finish_remote_session_end",
            "reconnect_to_listening",
            "handle_start_session",
            "handle_end_with_reason",
            "handle_recv_watchdog_timeout",
        ):
            body = function_body(worker, function)
            self.assertIn("ai_service_drain_pending_sr_events", body)

        process_body = function_body(worker, "process_cloud_result")
        self.assertIn('session_event_matches_optional(result, "wake_done")', process_body)
        self.assertIn('current_turn_event_matches(result, "turn_done")', process_body)
        self.assertGreaterEqual(process_body.count("ai_service_drain_pending_sr_events();"), 2)

    def test_vad_start_cancel_keeps_sr_speech_end_available(self) -> None:
        worker = read_text("components/service/src/ai/ai_service_worker.c")

        self.assertIn("static bool handle_cancel_on_vad_start(void)", worker)
        self.assertIn('send_cancel_for_current_turn("vad_start")', worker)
        self.assertIn("SR_SERVICE_EVENT_SPEECH_START", worker)

        vad_cancel_body = function_body(worker, "handle_cancel_on_vad_start")
        self.assertIn("AI_SERVICE_STATE_THINKING", vad_cancel_body)
        self.assertIn("AI_SERVICE_STATE_SPEAKING", vad_cancel_body)
        self.assertIn("ai_service_begin_cancel();", vad_cancel_body)
        self.assertIn("stop_audio_playback_best_effort();", vad_cancel_body)
        self.assertIn("ai_service_set_listening_state();", vad_cancel_body)
        self.assertNotIn("ai_service_drain_pending_sr_events", vad_cancel_body)

        consume_body = function_body(worker, "consume_pending_control")
        self.assertIn("cmd.type == AI_CMD_SR_EVENT", consume_body)
        self.assertIn("cmd.sr_event == SR_SERVICE_EVENT_SPEECH_START", consume_body)
        self.assertIn("cancelled ? AI_SERVICE_FLOW_DONE : ESP_OK", consume_body)

        audio_body = function_body(worker, "apply_audio_chunk_if_current")
        self.assertIn("ret == AI_SERVICE_FLOW_DONE", audio_body)


if __name__ == "__main__":
    unittest.main()
