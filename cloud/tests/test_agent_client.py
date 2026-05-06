import json
import sys
import tempfile
import threading
import unittest
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))

from clients.agent_client import AgentClient, ResourceResolver


class MockAgentHandler(BaseHTTPRequestHandler):
    received_payload = None

    def do_POST(self):
        length = int(self.headers["Content-Length"])
        MockAgentHandler.received_payload = json.loads(self.rfile.read(length).decode("utf-8"))
        response = {
            "ok": True,
            "data": {
                "status": "completed",
                "summary": "mock-agent ok",
                "artifacts": [],
                "logs_ref": "mock-session",
            },
            "error": None,
            "trace_id": "test-trace",
        }
        body = json.dumps(response).encode("utf-8")
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, format, *args):
        return


class AgentClientTest(unittest.TestCase):
    def setUp(self):
        MockAgentHandler.received_payload = None
        self.server = ThreadingHTTPServer(("127.0.0.1", 0), MockAgentHandler)
        self.thread = threading.Thread(target=self.server.serve_forever, daemon=True)
        self.thread.start()

    def tearDown(self):
        self.server.shutdown()
        self.thread.join(timeout=2)
        self.server.server_close()

    def write_config(self):
        host, port = self.server.server_address
        tmp = tempfile.NamedTemporaryFile("w", delete=False, encoding="utf-8")
        with tmp:
            json.dump({
                "resources": {
                    "agent": {
                        "default": "mock-agent",
                        "items": {
                            "mock-agent": {
                                "url": f"http://{host}:{port}/v1/agent/run",
                                "timeout_ms": 5000,
                                "backend": "hermes",
                                "protocol": "http",
                                "model": "gemini-2.5-flash"
                            }
                        },
                    }
                }
            }, tmp)
        return Path(tmp.name)

    def test_calls_hermes_http_agent_client(self):
        client = AgentClient(ResourceResolver(self.write_config()))

        result = client.run(
            "用一句话回复 OK",
            "/workspace/project",
            mode="session",
            model="qwen3.6-flash",
            user_id="user-1",
            device_id="esp32-001",
            session_id="conv-1",
            metadata={"locale": "zh-CN"},
        )

        self.assertEqual(result.status, "completed")
        self.assertEqual(result.summary, "mock-agent ok")
        self.assertEqual(result.logs_ref, "mock-session")
        self.assertIsNotNone(result.diagnostics)
        self.assertIn("agent_http_total_ms", result.diagnostics)
        self.assertEqual(MockAgentHandler.received_payload["task"], "用一句话回复 OK")
        self.assertEqual(MockAgentHandler.received_payload["workspace"], "/workspace/project")
        self.assertEqual(MockAgentHandler.received_payload["mode"], "session")
        self.assertEqual(MockAgentHandler.received_payload["model"], "qwen3.6-flash")
        self.assertEqual(MockAgentHandler.received_payload["user_id"], "user-1")
        self.assertEqual(MockAgentHandler.received_payload["device_id"], "esp32-001")
        self.assertEqual(MockAgentHandler.received_payload["session_id"], "conv-1")
        self.assertEqual(MockAgentHandler.received_payload["metadata"], {"locale": "zh-CN"})
        self.assertEqual(MockAgentHandler.received_payload["timeout_ms"], 5000)

    def test_uses_constructor_defaults_like_other_resource_clients(self):
        client = AgentClient(
            ResourceResolver(self.write_config()),
            model="qwen3.6-flash",
            timeout_ms=7000,
            metadata={"locale": "zh-CN"},
        )

        result = client.run("使用默认配置回复 OK", "/workspace/project")

        self.assertEqual(result.status, "completed")
        self.assertEqual(result.summary, "mock-agent ok")
        self.assertEqual(MockAgentHandler.received_payload["model"], "qwen3.6-flash")
        self.assertEqual(MockAgentHandler.received_payload["timeout_ms"], 7000)
        self.assertEqual(MockAgentHandler.received_payload["metadata"], {"locale": "zh-CN"})

    def test_uses_endpoint_model_when_constructor_model_is_omitted(self):
        client = AgentClient(ResourceResolver(self.write_config()))

        result = client.run("使用资源默认模型回复 OK", "/workspace/project")

        self.assertEqual(result.status, "completed")
        self.assertEqual(result.summary, "mock-agent ok")
        self.assertEqual(MockAgentHandler.received_payload["model"], "gemini-2.5-flash")

    def test_calls_direct_mock_agent_for_smoke_prompts(self):
        tmp = tempfile.NamedTemporaryFile("w", delete=False, encoding="utf-8")
        with tmp:
            json.dump({
                "resources": {
                    "agent": {
                        "default": "mock-agent",
                        "items": {
                            "mock-agent": {
                                "url": "mock://agent/run",
                                "timeout_ms": 5000,
                                "backend": "mock",
                                "protocol": "http"
                            }
                        },
                    }
                }
            }, tmp)
        client = AgentClient(ResourceResolver(Path(tmp.name)))

        for prompt in ["hello", "你是我的个人助手--小叮当", "你是谁"]:
            result = client.run(prompt, "/workspace/project")
            self.assertEqual(result.status, "completed")
            self.assertIn(prompt, result.summary)
            self.assertEqual(result.summary, f"mock agent ok: {prompt}")
            self.assertEqual(result.logs_ref, "mock://mock-agent")


if __name__ == "__main__":
    unittest.main()
