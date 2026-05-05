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

from clients.agent_client import ResourceResolver
from clients.asr_client import AsrClient


class AsrHttpHandler(BaseHTTPRequestHandler):
    received_payload = None
    received_upload = None
    response = None

    def do_POST(self):
        length = int(self.headers["Content-Length"])
        body = self.rfile.read(length)
        if self.path == "/gradio_api/upload":
            AsrHttpHandler.received_upload = body
            self._write_json(["/tmp/gradio/audio.wav"])
            return
        if self.path == "/gradio_api/run/asr_inference":
            AsrHttpHandler.received_payload = json.loads(body.decode("utf-8"))
            if len(AsrHttpHandler.received_payload.get("data", [])) == 2:
                self._write_json({"data": ["funaudio demo through client", '[{"text":"funaudio demo through client"}]'], "duration": 0.5})
                return
            self._write_json({"data": ["qwen demo through client", "English"], "duration": 0.5})
            return

        AsrHttpHandler.received_payload = json.loads(body.decode("utf-8"))
        self._write_json(AsrHttpHandler.response)

    def _write_json(self, value):
        body = json.dumps(value, ensure_ascii=False).encode("utf-8")
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, format, *args):
        return


class AsrClientTest(unittest.TestCase):
    def setUp(self):
        AsrHttpHandler.received_payload = None
        AsrHttpHandler.received_upload = None
        AsrHttpHandler.response = {
            "ok": True,
            "data": {
                "status": "completed",
                "text": "你好，像素灵魂",
                "language": "zh-CN",
                "duration_ms": 1200,
                "segments": [{"text": "你好，像素灵魂"}],
                "logs_ref": "asr-log",
            },
            "error": None,
        }
        self.server = ThreadingHTTPServer(("127.0.0.1", 0), AsrHttpHandler)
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

    def write_config(self, default="mock-asr"):
        host, port = self.server.server_address
        config = {
            "resources": {
                "asr": {
                    "default": default,
                    "items": {
                        "mock-asr": {
                            "url": "mock://asr/transcribe",
                            "timeout_ms": 5000,
                            "protocol": "http",
                            "api_format": "mock",
                        },
                        "qwen3-asr-flash-2026-02-10": {
                            "url": f"http://{host}:{port}/compatible-mode/v1/chat/completions",
                            "timeout_ms": 60000,
                            "protocol": "http",
                            "model": "qwen3-asr-flash-2026-02-10",
                            "api_format": "openai_chat",
                            "api_key_env": "DASHSCOPE_API_KEY",
                            "enable_itn": False,
                        },
                        "qwen3-asr-demo": {
                            "url": f"http://{host}:{port}",
                            "timeout_ms": 5000,
                            "protocol": "http",
                            "model": "qwen3-asr-demo",
                            "api_format": "qwen3_gradio",
                            "upload_path": "/gradio_api/upload",
                            "run_path": "/gradio_api/run/asr_inference",
                            "default_language": "auto",
                        },
                        "funaudio-asr-demo": {
                            "url": f"http://{host}:{port}",
                            "timeout_ms": 5000,
                            "protocol": "http",
                            "model": "FunAudio-ASR-1.5",
                            "api_format": "gradio_asr",
                            "upload_path": "/gradio_api/upload",
                            "run_path": "/gradio_api/run/asr_inference",
                            "data_spec": [
                                {"kind": "file"},
                                {"kind": "metadata", "key": "hotword", "default": ""},
                            ],
                            "data_type": ["file", "textbox"],
                            "timestamp_index": 1,
                        },
                    },
                }
            }
        }
        tmp = tempfile.NamedTemporaryFile("w", delete=False, encoding="utf-8")
        with tmp:
            json.dump(config, tmp)
        return Path(tmp.name)

    def test_calls_mock_asr_client(self):
        client = AsrClient(ResourceResolver(self.write_config()), language="zh-CN")

        result = client.transcribe("file://hello.wav")

        self.assertEqual(result.status, "completed")
        self.assertEqual(result.text, "mock asr text: file://hello.wav")
        self.assertEqual(result.language, "zh-CN")
        self.assertEqual(result.segments, [])
        self.assertEqual(result.logs_ref, "mock://mock-asr")

    def test_calls_openai_chat_asr_client(self):
        client = AsrClient(
            ResourceResolver(self.write_config()),
            resource_id="qwen3-asr-flash-2026-02-10",
            language="zh",
            metadata={"device_id": "esp32-001"},
        )

        with patch.dict(os.environ, {"DASHSCOPE_API_KEY": "test-key"}):
            result = client.transcribe(str(self.audio_path))

        self.assertEqual(result.status, "completed")
        self.assertEqual(result.text, "你好，像素灵魂")
        self.assertEqual(result.language, "zh-CN")
        self.assertEqual(result.duration_ms, None)
        self.assertEqual(result.segments, [])
        self.assertEqual(result.logs_ref, "asr-log")
        self.assertEqual(AsrHttpHandler.received_payload["model"], "qwen3-asr-flash-2026-02-10")
        self.assertEqual(AsrHttpHandler.received_payload["asr_options"], {"enable_itn": False, "language": "zh"})
        content = AsrHttpHandler.received_payload["messages"][0]["content"][0]
        self.assertEqual(content["type"], "input_audio")
        self.assertTrue(content["input_audio"]["data"].startswith("data:audio/"))

    def test_calls_qwen3_gradio_asr_client(self):
        client = AsrClient(ResourceResolver(self.write_config()), resource_id="qwen3-asr-demo", language="zh")

        result = client.transcribe(str(self.audio_path))

        self.assertEqual(result.status, "completed")
        self.assertEqual(result.text, "qwen demo through client")
        self.assertEqual(result.language, "English")
        self.assertEqual(result.duration_ms, 500)
        self.assertIn(b'name="files"', AsrHttpHandler.received_upload)
        self.assertEqual(AsrHttpHandler.received_payload["data"][2], "zh")
        self.assertEqual(AsrHttpHandler.received_payload["data"][0]["meta"], {"_type": "gradio.FileData"})

    def test_calls_gradio_asr_client(self):
        client = AsrClient(
            ResourceResolver(self.write_config()),
            resource_id="funaudio-asr-demo",
            metadata={"hotword": "像素灵魂"},
        )

        result = client.transcribe(str(self.audio_path))

        self.assertEqual(result.status, "completed")
        self.assertEqual(result.text, "funaudio demo through client")
        self.assertEqual(result.duration_ms, 500)
        self.assertEqual(result.segments, [{"text": "funaudio demo through client"}])
        self.assertEqual(AsrHttpHandler.received_payload["data"][1], "像素灵魂")
        self.assertEqual(AsrHttpHandler.received_payload["dataType"], ["file", "textbox"])

    def test_calls_qwen3_flash_candidate_http_resource(self):
        client = AsrClient(ResourceResolver(self.write_config()), resource_id="qwen3-asr-flash-2026-02-10")

        with patch.dict(os.environ, {"DASHSCOPE_API_KEY": "test-key"}):
            result = client.transcribe(str(self.audio_path))

        self.assertEqual(result.status, "completed")
        self.assertEqual(result.text, "你好，像素灵魂")
        self.assertEqual(AsrHttpHandler.received_payload["model"], "qwen3-asr-flash-2026-02-10")

    def test_default_resources_include_http_asr_candidate_only(self):
        resources = json.loads((ROOT / "configs" / "resources.json").read_text(encoding="utf-8"))
        items = resources["resources"]["asr"]["items"]

        self.assertEqual(items["qwen3-asr-flash-2026-02-10"]["api_format"], "openai_chat")
        self.assertEqual(items["qwen3-asr-flash-2026-02-10"]["protocol"], "http")
        self.assertEqual(items["qwen3-asr-flash-2026-02-10"]["api_key_env"], "DASHSCOPE_API_KEY")
        for resource_id in [
            "qwen3-asr-flash-realtime-2026-02-10",
            "fun-asr-realtime-2026-02-28",
            "fun-asr-flash-8k-realtime",
            "fun-asr-flash-8k-realtime-2026-01-28",
        ]:
            self.assertNotIn(resource_id, items)


if __name__ == "__main__":
    unittest.main()
