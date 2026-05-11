import json
import os
import sys
import tempfile
import threading
import unittest
import urllib.request
from http.server import ThreadingHTTPServer
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))

from app.device_api import DeviceAudioApp, create_default_app
from app.mock_e2e import run_mock_e2e
from app.mock_client import post_device_audio
from app.reply_text_builder import build_reply_text
from app.server import DeviceRequestHandler, parse_device_audio_body
from common import HermesSessionExporter, TraceArchive
from clients.agent_client.types import AgentRunResult
from clients.asr_client.types import AsrTranscriptionResult
from clients.tts_client.types import TtsSynthesisResult
from session import SessionManager


class FakeAsrClient:
    def __init__(self, text="明天天气怎么样"):
        self.text = text

    def transcribe(self, audio_ref, **kwargs):
        return AsrTranscriptionResult("completed", self.text, "zh-CN", 1200, [], None)


class FakeAgentClient:
    def __init__(self, summary="好呀，你想查哪个城市的天气呢？"):
        self.summary = summary

    def run(self, task, workspace, **kwargs):
        return AgentRunResult("completed", self.summary, [], "mock-log", {"hermes_session_id": "hermes-1"})


class FakeTtsClient:
    def synthesize(self, text, **kwargs):
        return TtsSynthesisResult("completed", "mock://tts/reply.mp3", "mp3", 900, None)


class FailingTtsClient:
    def synthesize(self, text, **kwargs):
        raise RuntimeError("TTS down")


class DeviceAppTest(unittest.TestCase):
    def make_app(self, asr=None, agent=None, tts=None):
        manager = SessionManager(
            agent or FakeAgentClient(),
            asr_client=asr or FakeAsrClient(),
            tts_client=tts or FakeTtsClient(),
        )
        return DeviceAudioApp(manager, workspace="/workspace/project")

    def test_success_response_maps_session_fields_to_device_protocol(self):
        app = self.make_app()

        response = app.handle_device_audio(
            audio_ref="/tmp/input.wav",
            metadata={
                "user_id": "user-1",
                "device_id": "pixel-soul-001",
                "session_id": "sess-1",
                "request_id": "req-1",
                "source": "button",
            },
        )

        self.assertTrue(response["ok"])
        self.assertEqual(response["status"], "completed")
        data = response["data"]
        self.assertEqual(data["session_id"], "sess-1")
        self.assertEqual(data["request_id"], "req-1")
        self.assertEqual(data["asr_text"], "明天天气怎么样")
        self.assertEqual(data["reply_text"], "好呀，你想查哪个城市的天气呢？")
        self.assertEqual(data["audio_url"], "mock://tts/reply.mp3")
        self.assertEqual(data["audio_meta"]["format"], "pcm_s16le")
        self.assertEqual(data["audio_meta"]["sample_rate"], 16000)
        self.assertEqual(data["audio_meta"]["channels"], 1)
        self.assertIn("total", data["timing_ms"])
        self.assertEqual(data["reply_transform"]["transform_type"], "clean_only")

    def test_device_reply_text_matches_tts_chunk_text(self):
        app = self.make_app(agent=FakeAgentClient("hello **city** https://example.com file:///tmp/a.wav mock://tts/1.mp3"))

        response = app.handle_device_audio(
            audio_ref="/tmp/input.wav",
            metadata={"device_id": "pixel-soul-001"},
        )

        self.assertTrue(response["ok"])
        data = response["data"]
        self.assertEqual(data["reply_text"], "hello city")
        self.assertEqual(data["tts_chunks"][0]["text"], "hello city")
        self.assertEqual(data["reply_transform"]["transform_type"], "clean_only")

    def test_trace_archive_writes_app_test_files(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            export_dir = root / "exports"
            export_dir.mkdir()
            export_path = export_dir / "hermes_session_hermes-1.jsonl"
            export_path.write_text(
                json.dumps({"id": "hermes-1", "messages": [{"role": "user", "content": "hi"}]}, ensure_ascii=False) + "\n",
                encoding="utf-8",
            )
            app = self.make_app()
            app.trace_archive = TraceArchive(root / "app_test", hermes_exporter=HermesSessionExporter([export_dir]))

            response = app.handle_device_audio(
                audio_ref="/tmp/input.wav",
                metadata={"device_id": "pixel-soul-001", "request_id": "req-1"},
            )

            trace_dir = Path(response["data"]["trace_dir"])
            self.assertTrue(trace_dir.is_dir())
            self.assertEqual(trace_dir.parent, root / "app_test")
            self.assertIn(response["trace_id"], trace_dir.name)
            self.assertTrue((trace_dir / "request.json").is_file())
            self.assertTrue((trace_dir / "response.json").is_file())
            self.assertTrue((trace_dir / "hermes_session.jsonl").is_file())
            self.assertTrue((trace_dir / "agent_raw.txt").is_file())
            self.assertTrue((trace_dir / "events.jsonl").is_file())
            self.assertEqual((trace_dir / "hermes_session.jsonl").read_text(encoding="utf-8"), export_path.read_text(encoding="utf-8"))
            self.assertEqual((trace_dir / "reply_text.txt").read_text(encoding="utf-8"), "好呀，你想查哪个城市的天气呢？")
            self.assertIn("trace_id:", (trace_dir / "summary.md").read_text(encoding="utf-8"))
            timing = json.loads((trace_dir / "timing.json").read_text(encoding="utf-8"))
            self.assertIn("reply_build_ms", timing)

    def test_trace_archive_does_not_write_fake_hermes_export_for_mock_ref(self):
        with tempfile.TemporaryDirectory() as tmp:
            app = self.make_app()
            app.trace_archive = TraceArchive(tmp, hermes_exporter=HermesSessionExporter([Path(tmp) / "empty"]))

            response = app.handle_device_audio(
                audio_ref="/tmp/input.wav",
                metadata={"device_id": "pixel-soul-001", "request_id": "req-1"},
            )

            trace_dir = Path(response["data"]["trace_dir"])
            self.assertFalse((trace_dir / "hermes_session.jsonl").exists())
            self.assertTrue((trace_dir / "hermes_session_missing.json").is_file())
            self.assertTrue((trace_dir / "agent_session_ref.json").is_file())

    def test_asr_empty_maps_to_fallback_reply(self):
        app = self.make_app(asr=FakeAsrClient(text=""))

        response = app.handle_device_audio(audio_ref="/tmp/input.wav", metadata={"device_id": "d1"})

        self.assertFalse(response["ok"])
        self.assertEqual(response["error"]["phase"], "asr_empty")
        self.assertEqual(response["data"]["reply_text"], "没听清，可以再说一次吗？")
        self.assertIsNone(response["data"]["audio_url"])

    def test_tts_failure_maps_to_tts_fallback(self):
        app = self.make_app(tts=FailingTtsClient())

        response = app.handle_device_audio(audio_ref="/tmp/input.wav", metadata={"device_id": "d1"})

        self.assertFalse(response["ok"])
        self.assertEqual(response["error"]["phase"], "tts_error")
        self.assertEqual(response["data"]["reply_text"], "我已经生成回复，但语音合成失败了。")

    def test_json_body_parser_accepts_audio_ref(self):
        payload = {
            "user_id": "user-1",
            "device_id": "dev-1",
            "audio_ref": "file:///tmp/input.wav",
            "metadata": {"source": "test"},
        }

        audio_ref, metadata = parse_device_audio_body(
            "application/json",
            json.dumps(payload).encode("utf-8"),
        )

        self.assertEqual(audio_ref, "file:///tmp/input.wav")
        self.assertEqual(metadata["source"], "test")
        self.assertEqual(metadata["device_id"], "dev-1")

    def test_http_server_json_smoke(self):
        app = self.make_app()

        class Handler(DeviceRequestHandler):
            device_app = app

        old_env = os.environ.get("CLOUD_ENABLE_LEGACY_REST")
        os.environ["CLOUD_ENABLE_LEGACY_REST"] = "1"
        server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        try:
            port = server.server_address[1]
            payload = json.dumps({
                "audio_ref": "file:///tmp/input.wav",
                "device_id": "dev-http",
                "request_id": "req-http",
                "metadata": {"source": "test"},
            }).encode("utf-8")
            request = urllib.request.Request(
                f"http://127.0.0.1:{port}/v1/device/audio",
                data=payload,
                headers={"Content-Type": "application/json"},
                method="POST",
            )

            with urllib.request.urlopen(request, timeout=5) as response:
                body = json.loads(response.read().decode("utf-8"))

            self.assertTrue(body["ok"])
            self.assertEqual(body["data"]["device_id"], "dev-http")
            self.assertEqual(body["data"]["reply_text"], "好呀，你想查哪个城市的天气呢？")
        finally:
            server.shutdown()
            server.server_close()
            thread.join(timeout=2)
            if old_env is None:
                os.environ.pop("CLOUD_ENABLE_LEGACY_REST", None)
            else:
                os.environ["CLOUD_ENABLE_LEGACY_REST"] = old_env

    def test_mock_client_to_server_full_chain_uses_mock_resources(self):
        with tempfile.TemporaryDirectory() as tmp:
            config_path = Path(tmp) / "resources.json"
            config_path.write_text(json.dumps(_mock_resources_config()), encoding="utf-8")
            app = create_default_app(
                config_path=config_path,
                workspace="/workspace/project",
                trace_archive_dir=Path(tmp) / "app_test",
            )

            class Handler(DeviceRequestHandler):
                device_app = app

            old_env = os.environ.get("CLOUD_ENABLE_LEGACY_REST")
            os.environ["CLOUD_ENABLE_LEGACY_REST"] = "1"
            server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
            thread = threading.Thread(target=server.serve_forever, daemon=True)
            thread.start()
            try:
                port = server.server_address[1]
                response = post_device_audio(
                    f"http://127.0.0.1:{port}",
                    audio_ref="file:///tmp/mock-client.wav",
                    metadata={
                        "source": "test",
                        "device_id": "mock-device",
                        "session_id": "mock-session",
                        "request_id": "mock-request",
                    },
                    timeout=5,
                )

                self.assertTrue(response["ok"])
                data = response["data"]
                self.assertEqual(data["device_id"], "mock-device")
                self.assertEqual(data["session_id"], "mock-session")
                self.assertEqual(data["request_id"], "mock-request")
                self.assertEqual(data["asr_text"], "mock asr text: file:///tmp/mock-client.wav")
                self.assertEqual(data["reply_text"], "mock agent ok: mock asr text:")
                self.assertEqual(data["audio_url"], "mock://tts/mock-tts.mp3")
                self.assertTrue(Path(data["trace_dir"]).is_dir())
                self.assertFalse((Path(data["trace_dir"]) / "hermes_session.jsonl").exists())
                self.assertTrue((Path(data["trace_dir"]) / "agent_session_ref.json").is_file())
            finally:
                server.shutdown()
                server.server_close()
                thread.join(timeout=2)
                if old_env is None:
                    os.environ.pop("CLOUD_ENABLE_LEGACY_REST", None)
                else:
                    os.environ["CLOUD_ENABLE_LEGACY_REST"] = old_env

    def test_mock_e2e_writes_to_requested_app_test_dir(self):
        with tempfile.TemporaryDirectory() as tmp:
            response = run_mock_e2e(output_dir=tmp)

            self.assertTrue(response["ok"])
            trace_dir = Path(response["data"]["trace_dir"])
            self.assertEqual(trace_dir.parent, Path(tmp))
            self.assertTrue((trace_dir / "summary.md").is_file())

    def test_reply_text_builder_cleans_format_noise(self):
        result = build_reply_text("好呀，我需要 **城市名**。🌦️ https://example.com file:///tmp/a.wav mock://tts/1.mp3")

        self.assertEqual(result.reply_text, "好呀，我需要 城市名。")
        self.assertTrue(result.changed)


if __name__ == "__main__":
    unittest.main()


def _mock_resources_config():
    return {
        "resources": {
            "asr": {
                "default": "mock-asr",
                "items": {
                    "mock-asr": {
                        "url": "mock://asr/transcribe",
                        "timeout_ms": 5000,
                        "protocol": "http",
                        "api_format": "mock",
                    }
                },
            },
            "agent": {
                "default": "mock-agent",
                "items": {
                    "mock-agent": {
                        "url": "mock://agent/run",
                        "timeout_ms": 5000,
                        "backend": "mock",
                        "protocol": "http",
                    }
                },
            },
            "tts": {
                "default": "mock-tts",
                "items": {
                    "mock-tts": {
                        "url": "mock://tts/synthesize",
                        "timeout_ms": 5000,
                        "backend": "mock",
                        "protocol": "http",
                        "api_format": "mock",
                        "default_format": "mp3",
                    }
                },
            },
        }
    }
