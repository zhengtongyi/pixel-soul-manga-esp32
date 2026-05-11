import json
import os
import sys
import tempfile
import threading
import unittest
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))

from clients.agent_client.resolver import ResourceEndpoint
from clients.asr_client.requests import openai_chat_request


class OpenAiChatAsrHttpHandler(BaseHTTPRequestHandler):
    received_payload = None
    received_auth = None
    response = None

    def do_POST(self):
        length = int(self.headers["Content-Length"])
        OpenAiChatAsrHttpHandler.received_auth = self.headers.get("Authorization")
        OpenAiChatAsrHttpHandler.received_payload = json.loads(self.rfile.read(length).decode("utf-8"))
        body = json.dumps(OpenAiChatAsrHttpHandler.response, ensure_ascii=False).encode("utf-8")
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, format, *args):
        return


class OpenAiChatAsrRequestTest(unittest.TestCase):
    def setUp(self):
        OpenAiChatAsrHttpHandler.received_payload = None
        OpenAiChatAsrHttpHandler.received_auth = None
        OpenAiChatAsrHttpHandler.response = {
            "id": "chatcmpl-test",
            "choices": [
                {
                    "message": {
                        "content": "direct api asr ok",
                        "annotations": [{"language": "英文 / English"}],
                    }
                }
            ],
        }
        self.server = ThreadingHTTPServer(("127.0.0.1", 0), OpenAiChatAsrHttpHandler)
        self.thread = threading.Thread(target=self.server.serve_forever, daemon=True)
        self.thread.start()
        tmp = tempfile.NamedTemporaryFile("wb", delete=False, suffix=".wav")
        with tmp:
            tmp.write(b"RIFF\x24\x00\x00\x00WAVEfmt ")
        self.audio_path = Path(tmp.name)

    def tearDown(self):
        self.server.shutdown()
        self.thread.join(timeout=2)
        self.server.server_close()
        self.audio_path.unlink(missing_ok=True)

    def endpoint(self):
        host, port = self.server.server_address
        return ResourceEndpoint(
            "asr",
            "dashscope-openai-asr",
            f"http://{host}:{port}/compatible-mode/v1/chat/completions",
            5000,
            None,
            "http",
            "qwen3-asr-flash-2026-02-10",
            {"api_format": "openai_chat", "api_key_env": "DASHSCOPE_API_KEY", "enable_itn": False},
        )

    def test_posts_local_audio_to_dashscope_compatible_api(self):
        with patch.dict(os.environ, {"DASHSCOPE_API_KEY": "test-key"}):
            result = openai_chat_request.OpenAiChatRequest().run(self.endpoint(), {
                "audio_ref": str(self.audio_path),
                "language": "en",
                "timeout_ms": 5000,
            })

        self.assertEqual(result.status, "completed")
        self.assertEqual(result.text, "direct api asr ok")
        self.assertEqual(result.language, "英文 / English")
        self.assertEqual(result.logs_ref, "chatcmpl-test")
        self.assertEqual(OpenAiChatAsrHttpHandler.received_auth, "Bearer test-key")
        self.assertEqual(OpenAiChatAsrHttpHandler.received_payload["model"], "qwen3-asr-flash-2026-02-10")
        self.assertEqual(OpenAiChatAsrHttpHandler.received_payload["stream"], False)
        self.assertEqual(OpenAiChatAsrHttpHandler.received_payload["asr_options"], {"enable_itn": False, "language": "en"})
        content = OpenAiChatAsrHttpHandler.received_payload["messages"][0]["content"][0]
        self.assertEqual(content["type"], "input_audio")
        self.assertTrue(content["input_audio"]["data"].startswith("data:audio/"))

    def test_accepts_standard_asr_envelope(self):
        OpenAiChatAsrHttpHandler.response = {
            "ok": True,
            "data": {
                "text": "标准 ASR 响应",
                "language": "zh-CN",
                "logs_ref": "asr-log",
            },
            "error": None,
        }

        with patch.dict(os.environ, {"DASHSCOPE_API_KEY": "test-key"}):
            result = openai_chat_request.OpenAiChatRequest().run(self.endpoint(), {
                "audio_ref": "https://example.test/audio.wav",
                "timeout_ms": 5000,
            })

        self.assertEqual(result.text, "标准 ASR 响应")
        self.assertEqual(result.language, "zh-CN")
        self.assertEqual(result.logs_ref, "asr-log")

    def test_reads_api_key_from_asr_env_config(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            env_path = Path(tmpdir) / "asr.env"
            env_path.write_text("DASHSCOPE_API_KEY=sk-asr-local\n", encoding="utf-8")
            old_value = os.environ.pop("DASHSCOPE_API_KEY", None)
            original_asr_env_path = openai_chat_request._asr_env_path
            openai_chat_request._asr_env_path = lambda: env_path
            try:
                result = openai_chat_request.OpenAiChatRequest().run(self.endpoint(), {
                    "audio_ref": str(self.audio_path),
                    "timeout_ms": 5000,
                })
            finally:
                openai_chat_request._asr_env_path = original_asr_env_path
                if old_value is not None:
                    os.environ["DASHSCOPE_API_KEY"] = old_value

        self.assertEqual(result.text, "direct api asr ok")
        self.assertEqual(OpenAiChatAsrHttpHandler.received_auth, "Bearer sk-asr-local")

    def test_environment_api_key_overrides_asr_env_config(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            env_path = Path(tmpdir) / "asr.env"
            env_path.write_text("DASHSCOPE_API_KEY=sk-asr-file\n", encoding="utf-8")
            original_asr_env_path = openai_chat_request._asr_env_path
            openai_chat_request._asr_env_path = lambda: env_path
            try:
                with patch.dict(os.environ, {"DASHSCOPE_API_KEY": "sk-asr-env"}):
                    result = openai_chat_request.OpenAiChatRequest().run(self.endpoint(), {
                        "audio_ref": str(self.audio_path),
                        "timeout_ms": 5000,
                    })
            finally:
                openai_chat_request._asr_env_path = original_asr_env_path

        self.assertEqual(result.text, "direct api asr ok")
        self.assertEqual(OpenAiChatAsrHttpHandler.received_auth, "Bearer sk-asr-env")


if __name__ == "__main__":
    unittest.main()
