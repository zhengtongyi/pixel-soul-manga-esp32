import pathlib
import unittest


REPO_ROOT = pathlib.Path(__file__).resolve().parents[2]


def read_text(path: str) -> str:
    return (REPO_ROOT / path).read_text(encoding="utf-8")


def source_text_under(*roots: str) -> str:
    chunks: list[str] = []
    for root in roots:
        for path in (REPO_ROOT / root).rglob("*"):
            if "docs/archive" in path.as_posix() or "__pycache__" in path.parts:
                continue
            if path.suffix in {".c", ".h", ".py", ".md"}:
                chunks.append(path.read_text(encoding="utf-8"))
    return "\n".join(chunks)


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
    def test_current_tree_has_no_removed_protocol_names(self) -> None:
        source = source_text_under("components", "main", "tools", "docs")
        forbidden = (
            "audio" + "_chunk",
            "audio_stream" + "_start",
            "audio_stream" + "_end",
            "turn" + "_cancelled",
            "recv" + "_watchdog",
            "wake" + "_done",
        )

        for token in forbidden:
            self.assertNotIn(token, source)

    def test_public_ai_service_is_controller_not_io_worker(self) -> None:
        controller = read_text("components/service/src/ai/ai_service.c")
        public_header = read_text("components/service/include/ai_service.h")
        private_header = read_text("components/service/src/ai/ai_service_worker.h")
        removed_submit_api = "ai_service_" "submit_pcm_turn"

        for token in (
            '#include "audio_service.h"',
            '#include "network_service.h"',
            "ws_client_recv_next",
            "audio_service_write_output",
            "audio_service_start_output",
            removed_submit_api,
        ):
            self.assertNotIn(token, controller)
            self.assertNotIn(token, public_header)

        self.assertNotIn("AI_CMD_" "SUBMIT_PCM_TURN", private_header)

        self.assertIn("ai_service_ctx_t s_ai", controller)
        self.assertIn("ai_service_worker_task", controller)
        self.assertIn("post_command", controller)
        self.assertIn("ai_service_on_sr_event", controller)
        self.assertIn("sr_service_start(&sr_config, ai_service_on_sr_event, NULL)", controller)

    def test_worker_owns_cloud_session_gate_and_playback_io(self) -> None:
        worker = read_text("components/service/src/ai/ai_service_worker.c")
        cmake = read_text("components/service/CMakeLists.txt")

        for token in (
            '#include "audio_service.h"',
            '#include "network_service.h"',
            "ws_client_recv_next_timeout",
            "ws_client_send_wake_start",
            "ws_client_send_binary_stream_chunk",
            "ws_client_send_session_close",
            "sr_service_stream_read",
            "reset_input_stream_current",
            "audio_service_write_output",
            "audio_service_start_output",
        ):
            self.assertIn(token, worker)

        self.assertIn('"src/ai/ai_service_worker.c"', cmake)

    def test_private_worker_boundary_is_not_public_api(self) -> None:
        public_header = read_text("components/service/include/ai_service.h")
        private_header = read_text("components/service/src/ai/ai_service_worker.h")

        self.assertNotIn("ai_service_worker", public_header)
        self.assertIn("extern ai_service_ctx_t s_ai", private_header)
        self.assertIn("ai_service_worker_handle_command", private_header)

    def test_session_message_timeout_has_product_upper_bound(self) -> None:
        public_header = read_text("components/service/include/ai_service.h")
        controller = read_text("components/service/src/ai/ai_service.c")
        worker = read_text("components/service/src/ai/ai_service_worker.c")

        self.assertIn("#define AI_SERVICE_DEFAULT_SERVER_MESSAGE_TIMEOUT_MS  60000U", public_header)
        self.assertIn("#define AI_SERVICE_MAX_SERVER_MESSAGE_TIMEOUT_MS      120000U", public_header)
        self.assertIn("resolve_server_message_timeout_ms", controller)
        self.assertIn("configured_ms > AI_SERVICE_MAX_SERVER_MESSAGE_TIMEOUT_MS", controller)
        self.assertIn("return AI_SERVICE_MAX_SERVER_MESSAGE_TIMEOUT_MS;", controller)
        self.assertIn("AI_SERVICE_RECV_POLL_TIMEOUT_MS", worker)
        self.assertIn("handle_server_message_timeout", worker)
        self.assertIn("last_server_message_ms", worker)

    def test_wake_path_requires_reset_before_opening_gate(self) -> None:
        worker = read_text("components/service/src/ai/ai_service_worker.c")
        body = function_body(worker, "send_wake_start_and_open_gate")

        self.assertIn("send_wake_start_current()", body)
        self.assertIn("reset_input_stream_current()", body)
        self.assertIn("AI_SERVICE_CLIENT_INTERNAL_REASON", body)
        self.assertIn("set_input_audio_gate(true);", body)
        self.assertLess(body.index("reset_input_stream_current()"), body.index("set_input_audio_gate(true);"))

    def test_cloud_results_follow_session_turn_protocol(self) -> None:
        worker = read_text("components/service/src/ai/ai_service_worker.c")
        body = function_body(worker, "process_cloud_result")

        for token in (
            "WS_CLIENT_RESULT_TURN_NEW",
            "WS_CLIENT_RESULT_OUTPUT_TEXT",
            "WS_CLIENT_RESULT_STREAM_DATA",
            "WS_CLIENT_RESULT_TURN_DONE",
            "WS_CLIENT_RESULT_SESSION_CLOSE",
            "WS_CLIENT_RESULT_CLOUD_ERROR",
            "recover_server_busy(result)",
        ):
            self.assertIn(token, body)

        self.assertIn("session_matches_required(result)", body)
        self.assertIn("report_session_close_mismatch(result)", body)
        self.assertNotIn("session_matches_optional(result)", body)

    def test_output_text_is_not_audio_playback_state(self) -> None:
        worker = read_text("components/service/src/ai/ai_service_worker.c")
        text_body = function_body(worker, "handle_output_text")
        stream_body = function_body(worker, "apply_stream_data_if_current")

        self.assertIn("ai_service_update_reply_text(result->text);", text_body)
        self.assertNotIn("AI_SERVICE_STATE_SPEAKING", text_body)
        self.assertIn("AI_SERVICE_STATE_SPEAKING", stream_body)

    def test_worker_disabled_closes_current_session(self) -> None:
        worker = read_text("components/service/src/ai/ai_service_worker.c")
        body = function_body(worker, "handle_worker_disabled")

        self.assertIn("drain_pending_commands();", body)
        self.assertIn("stop_audio_playback_best_effort();", body)
        self.assertIn("set_input_audio_gate(false);", body)
        self.assertIn("send_session_close_current(AI_SERVICE_CLIENT_CLOSE_REASON)", body)
        self.assertIn("ai_service_cleanup_runtime();", body)

    def test_ws_client_control_messages_carry_trace_id(self) -> None:
        source = read_text("components/service/src/cloud/ws_client.c")

        self.assertIn("static void next_trace_id", source)
        self.assertGreaterEqual(source.count("next_trace_id(client, trace_id, sizeof(trace_id));"), 4)
        self.assertIn("cloud_protocol_build_session_start", source)
        self.assertIn("cloud_protocol_build_wake_start", source)
        self.assertIn("cloud_protocol_build_session_close", source)
        self.assertIn("cloud_protocol_build_error", source)

    def test_mock_and_docs_match_current_protocol_boundaries(self) -> None:
        mock = read_text("tools/ai_session_mock_server.py")
        docs_readme = read_text("docs/README.md")
        protocol = read_text("docs/抽象AI会话WebSocket协议.md")
        summary = read_text("docs/端云协议摘要.md")

        self.assertNotIn("session_" "mismatch", mock)
        self.assertIn("session_id_mismatch", mock)
        self.assertIn("keep_session_open_after_busy", mock)
        self.assertNotIn("设备侧" "AI会话业务模型", docs_readme)
        self.assertIn("| `error` | Client 上报协议错误或诊断错误", protocol)
        self.assertIn("设备可发送 `error(code=\"session_id_mismatch\"", summary)


if __name__ == "__main__":
    unittest.main()
