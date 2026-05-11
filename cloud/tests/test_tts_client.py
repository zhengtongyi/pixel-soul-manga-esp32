import json
import os
import sys
import tempfile
import threading
import unittest
import wave
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))

from clients.agent_client import ResourceResolver
from clients.tts_client import TtsClient
from clients.tts_client.requests import dashscope_multimodal_request


class TtsHttpHandler(BaseHTTPRequestHandler):
    received_payload = None
    received_headers = None
    received_headers_by_path = {}
    received_uploads = []

    def do_POST(self):
        length = int(self.headers["Content-Length"])
        body = self.rfile.read(length)
        TtsHttpHandler.received_headers = dict(self.headers)
        TtsHttpHandler.received_headers_by_path[self.path] = dict(self.headers)
        if self.path == "/gradio_api/upload":
            TtsHttpHandler.received_uploads.append(body)
            self._write_json(["/tmp/gradio/prompt.wav"])
            return

        if self.path == "/gradio_api/mcp/":
            parsed = json.loads(body.decode("utf-8"))
            TtsHttpHandler.received_payload = parsed
            method = parsed.get("method") if isinstance(parsed, dict) else None
            req_id = parsed.get("id") if isinstance(parsed, dict) else ""
            if method == "initialize":
                self._write_sse("data: " + json.dumps({"jsonrpc": "2.0", "id": req_id, "result": {"protocolVersion": "2024-11-05", "capabilities": {}, "serverInfo": {"name": "Gradio", "version": "1.0"}}}) + "\n")
                return
            if method == "tools/call":
                self._write_sse(": ping\n\ndata: " + json.dumps({"jsonrpc": "2.0", "id": req_id, "result": {"content": [{"type": "text", "text": "http://example.test/gradio_api/file=audio.wav"}], "isError": False}}) + "\n")
                return
            self._write_sse("data: " + json.dumps({"jsonrpc": "2.0", "id": req_id, "error": {"code": -32601, "message": "Method not found"}}) + "\n")
            return

        TtsHttpHandler.received_payload = json.loads(body.decode("utf-8"))
        if self.path == "/api/v1/services/aigc/multimodal-generation/generation":
            self._write_json({
                "status_code": 200,
                "request_id": "dashscope-request",
                "output": {
                    "finish_reason": "stop",
                    "audio": {
                        "url": "https://example.test/tts/hello.mp3",
                        "id": "audio-id",
                        "expires_at": 1893456000,
                    },
                },
                "usage": {"characters": 8},
            })
            return
        if self.path == "/gradio_api/run/generate_audio":
            self._write_json({
                "data": [{"url": "http://example.test/gradio_api/file=audio.wav"}],
                "duration": 0.25,
            })
            return

        self._write_json({
            "ok": True,
            "data": {
                "status": "completed",
                "audio_url": "file://tts/hello.mp3",
                "format": "mp3",
                "duration_ms": 1800,
                "logs_ref": "tts-log",
            },
            "error": None,
            "trace_id": "test-trace",
        })

    def _write_json(self, value):
        body = json.dumps(value, ensure_ascii=False).encode("utf-8")
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def _write_sse(self, text):
        body = text.encode("utf-8")
        self.send_response(200)
        self.send_header("Content-Type", "text/event-stream")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, format, *args):
        return


class TtsClientTest(unittest.TestCase):
    def setUp(self):
        TtsHttpHandler.received_payload = None
        TtsHttpHandler.received_headers = None
        TtsHttpHandler.received_headers_by_path = {}
        TtsHttpHandler.received_uploads = []
        self.server = ThreadingHTTPServer(("127.0.0.1", 0), TtsHttpHandler)
        self.thread = threading.Thread(target=self.server.serve_forever, daemon=True)
        self.thread.start()
        self.output_dir = tempfile.TemporaryDirectory()
        prompt = tempfile.NamedTemporaryFile("wb", delete=False, suffix=".wav")
        with prompt:
            prompt.write(b"RIFF\x24\x00\x00\x00WAVEfmt ")
        self.prompt_audio = Path(prompt.name)

    def tearDown(self):
        self.server.shutdown()
        self.thread.join(timeout=2)
        self.server.server_close()
        self.output_dir.cleanup()
        self.prompt_audio.unlink(missing_ok=True)

    def write_config(self, default="mock-tts"):
        host, port = self.server.server_address
        config = {
            "resources": {
                "tts": {
                    "default": default,
                    "items": {
                        "mock-tts": {
                            "url": "mock://tts/synthesize",
                            "timeout_ms": 5000,
                            "backend": "mock",
                            "protocol": "http",
                            "api_format": "mock",
                            "default_format": "mp3",
                        },
                        "alibaba-tts": {
                            "url": f"http://{host}:{port}/v1/tts/synthesize",
                            "timeout_ms": 60000,
                            "backend": "alibaba",
                            "protocol": "http",
                            "api_format": "http_json",
                            "model": "qwen3-tts-instruct-flash",
                            "default_voice": "Cherry",
                            "default_format": "mp3",
                        },
                        "qwen3-tts-instruct-flash": {
                            "url": f"http://{host}:{port}/api/v1/services/aigc/multimodal-generation/generation",
                            "timeout_ms": 120000,
                            "backend": "alibaba",
                            "protocol": "http",
                            "api_format": "dashscope_multimodal",
                            "api_key_env": "DASHSCOPE_API_KEY",
                            "model": "qwen3-tts-instruct-flash",
                            "default_voice": "Cherry",
                            "default_format": "mp3",
                            "output_dir": self.output_dir.name,
                        },
                        "modelscope-voxcpm2-demo": {
                            "url": f"http://{host}:{port}/",
                            "timeout_ms": 240000,
                            "backend": "modelscope",
                            "protocol": "http",
                            "api_format": "mcp_streamable_http",
                            "model": "VoxCPM2-Demo",
                            "mcp_tool_name": "generate_tts_audio",
                            "default_format": "wav",
                            "upload_files": False,
                            "data_spec": [
                                {"kind": "text", "key": "text_input"},
                                {"kind": "metadata", "key": "control_instruction", "default": ""},
                            ],
                        },
                        "modelscope-cosyvoice2-demo": {
                            "url": f"http://{host}:{port}/",
                            "timeout_ms": 5000,
                            "backend": "modelscope",
                            "protocol": "http",
                            "api_format": "gradio_tts",
                            "model": "CosyVoice2-0.5B",
                            "upload_path": "/gradio_api/upload",
                            "run_path": "/gradio_api/run/generate_audio",
                            "default_format": "wav",
                            "data_spec": [
                                {"kind": "text"},
                                {"kind": "metadata", "key": "mode_checkbox_group", "default": "3s极速复刻"},
                                {"kind": "metadata", "key": "prompt_text", "default": ""},
                                {"kind": "file", "key": "prompt_wav_upload", "default": str(self.prompt_audio)},
                                {"kind": "file", "key": "prompt_wav_record", "default": str(self.prompt_audio)},
                                {"kind": "metadata", "key": "instruct_text", "default": ""},
                                {"kind": "metadata", "key": "seed", "default": 0},
                                {"kind": "metadata", "key": "stream", "default": "false"},
                            ],
                            "data_type": ["textbox", "radio", "textbox", "audio", "audio", "textbox", "number", "radio"],
                        },
                    },
                }
            }
        }
        tmp = tempfile.NamedTemporaryFile("w", delete=False, encoding="utf-8")
        with tmp:
            json.dump(config, tmp)
        return Path(tmp.name)

    def test_calls_mock_tts_client(self):
        client = TtsClient(ResourceResolver(self.write_config()), format="wav")

        result = client.synthesize("你好，像素灵魂")

        self.assertEqual(result.status, "completed")
        self.assertEqual(result.audio_url, "mock://tts/mock-tts.wav")
        self.assertEqual(result.format, "wav")
        self.assertEqual(result.duration_ms, None)
        self.assertEqual(result.logs_ref, "mock://mock-tts")

    def test_calls_http_json_tts_resource(self):
        client = TtsClient(
            ResourceResolver(self.write_config()),
            resource_id="alibaba-tts",
            voice="default",
            metadata={"device_id": "esp32-001"},
        )

        result = client.synthesize("你好，像素灵魂")

        self.assertEqual(result.status, "completed")
        self.assertEqual(result.audio_url, "file://tts/hello.mp3")
        self.assertEqual(result.format, "mp3")
        self.assertEqual(result.duration_ms, 1800)
        self.assertEqual(result.logs_ref, "tts-log")
        self.assertEqual(TtsHttpHandler.received_payload["text"], "你好，像素灵魂")
        self.assertEqual(TtsHttpHandler.received_payload["model"], "qwen3-tts-instruct-flash")
        self.assertEqual(TtsHttpHandler.received_payload["voice"], "default")
        self.assertEqual(TtsHttpHandler.received_payload["metadata"], {"device_id": "esp32-001"})
        self.assertEqual(TtsHttpHandler.received_payload["timeout_ms"], 60000)

    def test_calls_dashscope_multimodal_tts_resource(self):
        client = TtsClient(ResourceResolver(self.write_config()), resource_id="qwen3-tts-instruct-flash")

        with patch.dict(os.environ, {"DASHSCOPE_API_KEY": "test-key"}):
            result = client.synthesize("你好，像素灵魂")

        self.assertEqual(result.status, "completed")
        self.assertEqual(result.audio_url, "https://example.test/tts/hello.mp3")
        self.assertEqual(result.format, "mp3")
        self.assertEqual(result.logs_ref, "dashscope-request")
        self.assertEqual(TtsHttpHandler.received_headers["Authorization"], "Bearer test-key")
        self.assertEqual(TtsHttpHandler.received_payload["model"], "qwen3-tts-instruct-flash")
        self.assertEqual(TtsHttpHandler.received_payload["input"]["text"], "你好，像素灵魂")
        self.assertEqual(TtsHttpHandler.received_payload["input"]["voice"], "Cherry")
        self.assertEqual(TtsHttpHandler.received_payload["input"]["language_type"], "Auto")

    def test_reads_api_key_from_tts_env_config(self):
        client = TtsClient(ResourceResolver(self.write_config()), resource_id="qwen3-tts-instruct-flash")

        with tempfile.TemporaryDirectory() as tmpdir:
            env_path = Path(tmpdir) / "tts.env"
            env_path.write_text("DASHSCOPE_API_KEY=sk-tts-local\n", encoding="utf-8")
            old_value = os.environ.pop("DASHSCOPE_API_KEY", None)
            original_tts_env_path = dashscope_multimodal_request._tts_env_path
            dashscope_multimodal_request._tts_env_path = lambda: env_path
            try:
                result = client.synthesize("你好，像素灵魂")
            finally:
                dashscope_multimodal_request._tts_env_path = original_tts_env_path
                if old_value is not None:
                    os.environ["DASHSCOPE_API_KEY"] = old_value

        self.assertEqual(result.status, "completed")
        self.assertEqual(TtsHttpHandler.received_headers["Authorization"], "Bearer sk-tts-local")

    def test_environment_api_key_overrides_tts_env_config(self):
        client = TtsClient(ResourceResolver(self.write_config()), resource_id="qwen3-tts-instruct-flash")

        with tempfile.TemporaryDirectory() as tmpdir:
            env_path = Path(tmpdir) / "tts.env"
            env_path.write_text("DASHSCOPE_API_KEY=sk-tts-file\n", encoding="utf-8")
            original_tts_env_path = dashscope_multimodal_request._tts_env_path
            dashscope_multimodal_request._tts_env_path = lambda: env_path
            try:
                with patch.dict(os.environ, {"DASHSCOPE_API_KEY": "sk-tts-env"}):
                    result = client.synthesize("你好，像素灵魂")
            finally:
                dashscope_multimodal_request._tts_env_path = original_tts_env_path

        self.assertEqual(result.status, "completed")
        self.assertEqual(TtsHttpHandler.received_headers["Authorization"], "Bearer sk-tts-env")

    def test_calls_gradio_tts_resource(self):
        client = TtsClient(ResourceResolver(self.write_config()), resource_id="modelscope-cosyvoice2-demo")

        result = client.synthesize("你好，像素灵魂", metadata={"seed": 42})

        self.assertEqual(result.status, "completed")
        self.assertEqual(result.audio_url, "http://example.test/gradio_api/file=audio.wav")
        self.assertEqual(result.format, "wav")
        self.assertEqual(result.duration_ms, 250)
        self.assertTrue(result.logs_ref.startswith("gradio-tts:tts"))
        self.assertEqual(len(TtsHttpHandler.received_uploads), 2)
        self.assertIn(b'name="files"', TtsHttpHandler.received_uploads[0])
        self.assertEqual(TtsHttpHandler.received_payload["data"][0], "你好，像素灵魂")
        self.assertEqual(TtsHttpHandler.received_payload["data"][1], "3s极速复刻")
        self.assertEqual(TtsHttpHandler.received_payload["data"][6], 42)
        self.assertEqual(TtsHttpHandler.received_payload["dataType"], ["textbox", "radio", "textbox", "audio", "audio", "textbox", "number", "radio"])
        self.assertEqual(TtsHttpHandler.received_payload["data"][3]["meta"], {"_type": "gradio.FileData"})

    def test_gradio_tts_sends_cookie_from_env(self):
        client = TtsClient(ResourceResolver(self.write_config()), resource_id="modelscope-cosyvoice2-demo")
        client.endpoint.options["cookie_env"] = "MODELSCOPE_COOKIE"

        with patch.dict(os.environ, {"MODELSCOPE_COOKIE": "m_session_id=test; csrf_token=test"}):
            result = client.synthesize("你好，像素灵魂", metadata={"seed": 42})

        self.assertEqual(result.status, "completed")
        self.assertEqual(TtsHttpHandler.received_headers_by_path["/gradio_api/upload"]["Cookie"], "m_session_id=test; csrf_token=test")
        self.assertEqual(TtsHttpHandler.received_headers_by_path["/gradio_api/run/generate_audio"]["Cookie"], "m_session_id=test; csrf_token=test")

    def test_calls_mcp_streamable_http_tts_resource(self):
        client = TtsClient(ResourceResolver(self.write_config()), resource_id="modelscope-voxcpm2-demo")

        result = client.synthesize("你好，像素灵魂")

        self.assertEqual(result.status, "completed")
        self.assertEqual(result.audio_url, "http://example.test/gradio_api/file=audio.wav")
        self.assertEqual(result.format, "wav")
        self.assertTrue(result.logs_ref.startswith("mcp-tts:mcp"))
        # Verify JSON-RPC initialize was sent to MCP endpoint
        self.assertEqual(TtsHttpHandler.received_headers_by_path["/gradio_api/mcp/"]["Content-Type"], "application/json")

    def test_mcp_tts_sends_cookie_from_env(self):
        client = TtsClient(ResourceResolver(self.write_config()), resource_id="modelscope-voxcpm2-demo")
        client.endpoint.options["cookie_env"] = "MODELSCOPE_COOKIE"

        with patch.dict(os.environ, {"MODELSCOPE_COOKIE": "m_session_id=test; csrf_token=test"}):
            result = client.synthesize("你好，像素灵魂")

        self.assertEqual(result.status, "completed")
        mcp_headers = TtsHttpHandler.received_headers_by_path.get("/gradio_api/mcp/", {})
        self.assertEqual(mcp_headers.get("Cookie"), "m_session_id=test; csrf_token=test")

    def test_rejects_low_sample_rate_prompt_audio(self):
        low_rate = tempfile.NamedTemporaryFile("wb", delete=False, suffix=".wav")
        low_rate.close()
        with wave.open(str(low_rate.name), "wb") as audio:
            audio.setnchannels(1)
            audio.setsampwidth(2)
            audio.setframerate(8000)
            audio.writeframes(b"\x00\x00" * 8000)
        low_rate_path = Path(low_rate.name)
        try:
            client = TtsClient(ResourceResolver(self.write_config()), resource_id="modelscope-cosyvoice2-demo")
            client.endpoint.options["min_prompt_sample_rate"] = 16000

            with self.assertRaisesRegex(RuntimeError, "sample rate 8000"):
                client.synthesize("你好，像素灵魂", metadata={"prompt_wav_upload": str(low_rate_path), "prompt_wav_record": str(low_rate_path)})
        finally:
            low_rate_path.unlink(missing_ok=True)

    def test_default_resources_include_free_quota_tts_models(self):
        resources = json.loads((ROOT / "configs" / "resources.json").read_text(encoding="utf-8"))
        items = resources["resources"]["tts"]["items"]

        for resource_id in [
            "qwen3-tts-instruct-flash",
            "qwen3-tts-instruct-flash-2026-01-26",
            "qwen3-tts-vd-2026-01-26",
            "qwen3-tts-vc-2026-01-22",
        ]:
            self.assertEqual(items[resource_id]["api_format"], "dashscope_multimodal")
            self.assertEqual(items[resource_id]["api_key_env"], "DASHSCOPE_API_KEY")
        for resource_id in [
            "qwen3-tts-instruct-flash-realtime",
            "qwen3-tts-instruct-flash-realtime-2026-01-22",
        ]:
            self.assertEqual(items[resource_id]["api_format"], "dashscope_realtime_ws")
            self.assertEqual(items[resource_id]["protocol"], "websocket")
            self.assertEqual(items[resource_id]["api_key_env"], "DASHSCOPE_API_KEY")

    def test_default_resources_include_modelscope_tts_spaces(self):
        resources = json.loads((ROOT / "configs" / "resources.json").read_text(encoding="utf-8"))
        self.assertEqual(resources["resources"]["tts"]["default"], "modelscope-voxcpm2-demo")
        items = resources["resources"]["tts"]["items"]

        gradio_ids = [
            "modelscope-cosyvoice2-demo",
            "modelscope-fun-cosyvoice3-demo",
            "modelscope-indextts2-demo",
        ]
        for resource_id in gradio_ids:
            self.assertEqual(items[resource_id]["api_format"], "gradio_tts")
            self.assertEqual(items[resource_id]["backend"], "modelscope")
            self.assertEqual(items[resource_id]["protocol"], "http")
        mcp_ids = [
            "modelscope-voxcpm2-demo",
            "qwen3-tts-custom-voice",
            "qwen3-tts-voice-design",
            "qwen3-tts-voice-clone",
        ]
        for resource_id in mcp_ids:
            self.assertEqual(items[resource_id]["api_format"], "mcp_streamable_http")
            self.assertEqual(items[resource_id]["timeout_ms"], 240000)
        self.assertEqual(items["modelscope-voxcpm2-demo"]["mcp_tool_name"], "generate_tts_audio")
        self.assertEqual(items["qwen3-tts-voice-design"]["mcp_tool_name"], "generate_voice_design")
        for resource_id in ["qwen3-tts-custom-voice", "qwen3-tts-voice-design", "qwen3-tts-voice-clone"]:
            self.assertEqual(items[resource_id]["cookie_env"], "MODELSCOPE_COOKIE")


if __name__ == "__main__":
    unittest.main()
