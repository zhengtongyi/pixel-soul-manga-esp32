import hashlib
import json
import os
import sys
import tempfile
import threading
import unittest
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))

from clients.agent_client.requests import hermes_request
from clients.agent_client.resolver import ResourceEndpoint


class HermesHttpHandler(BaseHTTPRequestHandler):
    received_payload = None
    received_headers = None
    response = None

    def do_POST(self):
        length = int(self.headers["Content-Length"])
        HermesHttpHandler.received_headers = self.headers
        HermesHttpHandler.received_payload = json.loads(self.rfile.read(length).decode("utf-8"))
        body = json.dumps(HermesHttpHandler.response, ensure_ascii=False).encode("utf-8")
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Server-Timing", "hermes;dur=12.3")
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, format, *args):
        return


class HermesRequestTest(unittest.TestCase):
    def setUp(self):
        HermesHttpHandler.received_payload = None
        HermesHttpHandler.received_headers = None
        HermesHttpHandler.response = {
            "ok": True,
            "data": {
                "status": "completed",
                "summary": "你好，我是小叮当",
                "artifacts": [],
                "logs_ref": "hermes-log",
            },
            "error": None,
        }
        self.server = ThreadingHTTPServer(("127.0.0.1", 0), HermesHttpHandler)
        self.thread = threading.Thread(target=self.server.serve_forever, daemon=True)
        self.thread.start()

    def tearDown(self):
        self.server.shutdown()
        self.thread.join(timeout=2)
        self.server.server_close()

    def endpoint(self, options=None, model=None, path="/v1/agent/run"):
        host, port = self.server.server_address
        return ResourceEndpoint("agent", "hermes", f"http://{host}:{port}{path}", 5000, "hermes", "http", model, options or {})

    def test_posts_project_payload_to_hermes_http(self):
        result = hermes_request.run(self.endpoint(), {
            "task": "你是谁",
            "workspace": "/workspace/project",
            "mode": "oneshot",
            "timeout_ms": 5000,
        })

        self.assertEqual(result.status, "completed")
        self.assertEqual(result.summary, "你好，我是小叮当")
        self.assertEqual(result.logs_ref, "hermes-log")
        self.assertEqual(HermesHttpHandler.received_payload["task"], "你是谁")

    def test_accepts_bare_hermes_text_response(self):
        HermesHttpHandler.response = {"text": "bare hermes ok"}

        result = hermes_request.run(self.endpoint(), {
            "task": "hello",
            "workspace": "/workspace/project",
            "mode": "oneshot",
            "timeout_ms": 5000,
        })

        self.assertEqual(result.status, "completed")
        self.assertEqual(result.summary, "bare hermes ok")

    def test_posts_openai_chat_payload_to_official_hermes_gateway(self):
        HermesHttpHandler.response = {
            "id": "chatcmpl-test",
            "object": "chat.completion",
            "choices": [{"message": {"role": "assistant", "content": "official gateway ok"}}],
        }

        result = hermes_request.run(self.endpoint({"api_format": "openai_chat"}, "hermes-agent", "/v1/chat/completions"), {
            "task": "hello",
            "workspace": "/workspace/project",
            "mode": "session",
            "model": "qwen3.6-flash",
            "user_id": "user-1",
            "device_id": "esp32-001",
            "session_id": "conv-1",
            "timeout_ms": 5000,
        })

        self.assertEqual(result.status, "completed")
        self.assertEqual(result.summary, "official gateway ok")
        self.assertIsNotNone(result.diagnostics)
        self.assertIn("agent_http_total_ms", result.diagnostics)
        self.assertIn("agent_http_ttfb_ms", result.diagnostics)
        self.assertIn("agent_http_read_ms", result.diagnostics)
        self.assertGreater(result.diagnostics["agent_request_bytes"], 0)
        self.assertGreater(result.diagnostics["agent_response_bytes"], 0)
        self.assertEqual(result.diagnostics["agent_endpoint_host"], "127.0.0.1")
        self.assertTrue(result.diagnostics["agent_endpoint_is_loopback"])
        self.assertEqual(result.diagnostics["agent_response_headers"], {"Server-Timing": "hermes;dur=12.3"})
        expected_session_id = hashlib.sha256("esp32-001:conv-1".encode("utf-8")).hexdigest()
        self.assertEqual(result.diagnostics["hermes_session_id"], expected_session_id)
        self.assertEqual(HermesHttpHandler.received_payload["model"], "qwen3.6-flash")
        self.assertEqual(HermesHttpHandler.received_payload["messages"], [{"role": "user", "content": "hello"}])
        self.assertFalse(HermesHttpHandler.received_payload["stream"])
        self.assertEqual(HermesHttpHandler.received_headers["X-Hermes-Session-Id"], expected_session_id)

    def test_llm_metadata_does_not_affect_openai_chat_payload(self):
        HermesHttpHandler.response = {
            "id": "chatcmpl-test",
            "object": "chat.completion",
            "choices": [{"message": {"role": "assistant", "content": "metadata ignored"}}],
        }

        result = hermes_request.run(self.endpoint({
            "api_format": "openai_chat",
            "hermes": {"profile": "gemini25-cliproxy", "port": 8644},
            "llm": {"model": "not-runtime-model", "provider": "metadata-only"},
        }, "gemini-2.5-flash", "/v1/chat/completions"), {
            "task": "hello",
            "workspace": "/workspace/project",
            "mode": "session",
            "timeout_ms": 5000,
        })

        self.assertEqual(result.summary, "metadata ignored")
        self.assertEqual(HermesHttpHandler.received_payload["model"], "gemini-2.5-flash")
        self.assertNotIn("llm", HermesHttpHandler.received_payload)
        self.assertNotIn("hermes", HermesHttpHandler.received_payload)

    def test_reads_api_key_from_agent_env_config(self):
        HermesHttpHandler.response = {
            "id": "chatcmpl-test",
            "object": "chat.completion",
            "choices": [{"message": {"role": "assistant", "content": "agent env ok"}}],
        }

        with tempfile.TemporaryDirectory() as tmpdir:
            env_path = Path(tmpdir) / "agent.env"
            env_path.write_text("API_SERVER_KEY=sk-hermes-localhost\n", encoding="utf-8")
            old_value = os.environ.pop("API_SERVER_KEY", None)
            original_agent_env_path = hermes_request._agent_env_path
            hermes_request._agent_env_path = lambda: env_path
            try:
                result = hermes_request.run(self.endpoint({
                    "api_format": "openai_chat",
                    "api_key_env": "API_SERVER_KEY",
                }, "gemini-2.5-flash", "/v1/chat/completions"), {
                    "task": "hello",
                    "workspace": "/workspace/project",
                    "mode": "session",
                    "timeout_ms": 5000,
                })
            finally:
                hermes_request._agent_env_path = original_agent_env_path
                if old_value is not None:
                    os.environ["API_SERVER_KEY"] = old_value

        self.assertEqual(result.summary, "agent env ok")
        self.assertEqual(HermesHttpHandler.received_headers["Authorization"], "Bearer sk-hermes-localhost")


if __name__ == "__main__":
    unittest.main()
