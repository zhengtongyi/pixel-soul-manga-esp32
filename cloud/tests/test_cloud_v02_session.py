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

from app.device_api import DeviceAudioApp
from app.server import DeviceRequestHandler
from app.ws_media_gateway import WebSocketMediaGateway
from clients.agent_client.types import AgentRunResult
from clients.asr_client.types import AsrTranscriptionResult
from clients.tts_client.types import TtsSynthesisResult
from common import TraceArchive
from session import DeviceEventType, SessionAudioRequest, SessionManager, SessionStartRequest
from session.events import RecordingEventSink
from session.events import SessionEvent


class FakeAsrClient:
    def __init__(self, text="明天天气怎么样"):
        self.text = text

    def transcribe(self, audio_ref, **kwargs):
        return AsrTranscriptionResult("completed", self.text, "zh-CN", 1200, [], None)


class BlockingAsrClient:
    def __init__(self):
        self.entered = threading.Event()
        self.release = threading.Event()

    def transcribe(self, audio_ref, **kwargs):
        self.entered.set()
        self.release.wait(timeout=2)
        return AsrTranscriptionResult("completed", "慢请求", "zh-CN", 1200, [], None)


class StreamingAgentClient:
    def __init__(self, chunks=None):
        self.chunks = chunks or ["好呀，", "我来想想。"]
        self.calls = []

    def run(self, task, workspace, **kwargs):
        self.calls.append({"task": task, "workspace": workspace, **kwargs})
        return AgentRunResult("completed", "".join(self.chunks), [], "mock-log", {})

    def run_streaming(self, task, workspace, **kwargs):
        self.calls.append({"task": task, "workspace": workspace, **kwargs})
        full = ""
        for chunk in self.chunks:
            full += chunk
            yield {"delta": chunk, "first_token_ms": 1.0}
        yield {"done": True, "full_text": full, "done_ms": 2.0, "first_token_ms": 1.0}


class FakeTtsClient:
    def __init__(self):
        self.calls = []

    def synthesize(self, text, **kwargs):
        self.calls.append({"text": text, **kwargs})
        return TtsSynthesisResult("completed", f"mock://tts/{len(self.calls)}.mp3", "mp3", 900, None)


class CloudV02SessionTest(unittest.TestCase):
    def audio_request(self, **overrides):
        values = {
            "audio_ref": "/tmp/input.wav",
            "workspace": "/workspace/project",
            "device_id": "pixel-soul-001",
            "session_id": "sess-1",
            "metadata": {"source": "test"},
            "timeout_ms": 30000,
        }
        values.update(overrides)
        return SessionAudioRequest(**values)

    def test_start_audio_status_event_end_flow_emits_media_events(self):
        sink = RecordingEventSink()
        tts = FakeTtsClient()
        manager = SessionManager(
            StreamingAgentClient(["第一句。", "第二句。"]),
            asr_client=FakeAsrClient("我们去哪玩"),
            tts_client=tts,
            event_sink=sink,
        )

        started = manager.start_session(SessionStartRequest(device_id="pixel-soul-001"))
        self.assertTrue(started["ok"])
        session_id = started["data"]["session_id"]
        self.assertEqual(started["data"]["state"], "idle")
        self.assertEqual(started["data"]["device_state_hint"], "listening")

        response = manager.handle_audio(self.audio_request(session_id=session_id))

        self.assertTrue(response["ok"])
        data = response["data"]
        self.assertEqual(data["state"], "idle")
        self.assertEqual(data["device_state_hint"], "listening")
        self.assertTrue(data["turn_id"])
        self.assertEqual(data["reply_text"], "第一句。第二句。")
        self.assertEqual([call["text"] for call in tts.calls], ["第一句。", "第二句。"])
        self.assertEqual(len(sink.binary_payloads), 2)
        event_types = [event.type for event in sink.events]
        self.assertIn("session_started", event_types)
        self.assertIn("asr_result", event_types)
        self.assertIn("reply_text_delta", event_types)
        self.assertIn("reply_sentence", event_types)
        self.assertIn("tts_chunk_begin", event_types)
        self.assertIn("tts_chunk_end", event_types)
        self.assertIn("tts_done", event_types)

        status = manager.get_status(type("Req", (), {"device_id": "pixel-soul-001"})())
        self.assertEqual(status["data"]["state"], "idle")
        self.assertEqual(status["data"]["device_state_hint"], "listening")

        event = manager.handle_event(type("Req", (), {
            "device_id": "pixel-soul-001",
            "session_id": session_id,
            "turn_id": data["turn_id"],
            "event_type": DeviceEventType.PLAYBACK_DONE,
            "client_time_ms": None,
            "metadata": None,
        })())
        self.assertTrue(event["ok"])
        self.assertEqual(event["data"]["state"], "idle")
        self.assertEqual(event["data"]["device_state_hint"], "listening")

        ended = manager.end_session(type("Req", (), {
            "device_id": "pixel-soul-001",
            "session_id": session_id,
            "reason": "test_end",
        })())
        self.assertTrue(ended["ok"])
        self.assertEqual(ended["data"]["state"], "idle")

    def test_repeated_wake_reuses_active_session(self):
        manager = SessionManager(StreamingAgentClient(), asr_client=FakeAsrClient(), tts_client=FakeTtsClient())

        first = manager.start_session(SessionStartRequest(device_id="pixel-soul-001"))
        second = manager.start_session(SessionStartRequest(device_id="pixel-soul-001"))

        self.assertEqual(first["data"]["session_id"], second["data"]["session_id"])
        self.assertTrue(second["data"]["reused"])

    def test_active_session_rejects_concurrent_audio_with_device_busy(self):
        asr = BlockingAsrClient()
        manager = SessionManager(
            StreamingAgentClient(),
            asr_client=asr,
            tts_client=FakeTtsClient(),
            lock_timeout_seconds=0.0,
        )
        started = manager.start_session(SessionStartRequest(device_id="pixel-soul-001"))
        session_id = started["data"]["session_id"]
        holder = {}

        thread = threading.Thread(
            target=lambda: holder.update(response=manager.handle_audio(self.audio_request(session_id=session_id))),
            daemon=True,
        )
        thread.start()
        self.assertTrue(asr.entered.wait(timeout=2))

        busy = manager.handle_audio(self.audio_request(session_id=session_id))

        self.assertFalse(busy["ok"])
        self.assertEqual(busy["error"]["code"], "DEVICE_BUSY")
        asr.release.set()
        thread.join(timeout=2)
        self.assertTrue(holder["response"]["ok"])

    def test_intent_precheck_shortcuts_stop_control(self):
        manager = SessionManager(
            StreamingAgentClient(),
            asr_client=FakeAsrClient("别说了"),
            tts_client=FakeTtsClient(),
        )
        started = manager.start_session(SessionStartRequest(device_id="pixel-soul-001"))

        response = manager.handle_audio(self.audio_request(session_id=started["data"]["session_id"]))

        self.assertTrue(response["ok"])
        self.assertEqual(response["data"]["state"], "idle")
        self.assertEqual(response["data"]["reply_text"], "好。")
        self.assertEqual(response["data"]["agent_summary"], "")

    def test_http_control_routes_and_trace_session_events(self):
        with tempfile.TemporaryDirectory() as tmp:
            sink = RecordingEventSink()
            app = DeviceAudioApp(
                SessionManager(
                    StreamingAgentClient(["你好。"]),
                    asr_client=FakeAsrClient("你好呀"),
                    tts_client=FakeTtsClient(),
                    event_sink=sink,
                ),
                workspace="/workspace/project",
                trace_archive=TraceArchive(Path(tmp)),
            )

            class Handler(DeviceRequestHandler):
                device_app = app

            old_env = os.environ.get("CLOUD_ENABLE_LEGACY_REST")
            os.environ["CLOUD_ENABLE_LEGACY_REST"] = "1"
            server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
            thread = threading.Thread(target=server.serve_forever, daemon=True)
            thread.start()
            try:
                base = f"http://127.0.0.1:{server.server_address[1]}"
                start = _post_json(base + "/v1/session/start", {"device_id": "dev-http"})
                session_id = start["data"]["session_id"]
                audio = _post_json(base + "/v1/session/audio", {
                    "audio_ref": "file:///tmp/input.wav",
                    "device_id": "dev-http",
                    "session_id": session_id,
                    "metadata": {"source": "test"},
                })

                self.assertTrue(audio["ok"])
                self.assertEqual(audio["data"]["state"], "idle")
                self.assertEqual(audio["data"]["device_state_hint"], "listening")
                trace_dir = Path(audio["data"]["trace_dir"])
                self.assertTrue((trace_dir / "session_events.jsonl").is_file())
                session_events = (trace_dir / "session_events.jsonl").read_text(encoding="utf-8")
                self.assertIn("tts_chunk_begin", session_events)

                status = json.loads(urllib.request.urlopen(base + "/v1/session/status?device_id=dev-http", timeout=5).read().decode("utf-8"))
                self.assertEqual(status["data"]["state"], "idle")
                self.assertEqual(status["data"]["device_state_hint"], "listening")
            finally:
                server.shutdown()
                server.server_close()
                thread.join(timeout=2)
                if old_env is None:
                    os.environ.pop("CLOUD_ENABLE_LEGACY_REST", None)
                else:
                    os.environ["CLOUD_ENABLE_LEGACY_REST"] = old_env

    def test_ws_media_gateway_sends_registered_events(self):
        async def run_case():
            gateway = WebSocketMediaGateway()
            connection = FakeWsConnection()
            await gateway.register("dev-ws", connection)
            await gateway.send_event_async("dev-ws", SessionEvent(
                type="session_state",
                device_id="dev-ws",
                session_id="sess-ws",
                data={"state": "idle", "cloud_state": "idle", "device_state_hint": "listening"},
            ))
            self.assertEqual(len(connection.messages), 1)
            payload = json.loads(connection.messages[0])
            self.assertEqual(payload["type"], "session_state")
            self.assertEqual(payload["data"]["state"], "idle")
            self.assertEqual(payload["data"]["device_state_hint"], "listening")

        import asyncio
        asyncio.run(run_case())


def _post_json(url, payload):
    request = urllib.request.Request(
        url,
        data=json.dumps(payload).encode("utf-8"),
        headers={"Content-Type": "application/json"},
        method="POST",
    )
    with urllib.request.urlopen(request, timeout=5) as response:
        return json.loads(response.read().decode("utf-8"))


class FakeWsConnection:
    def __init__(self):
        self.messages = []

    async def send(self, payload):
        self.messages.append(payload)


if __name__ == "__main__":
    unittest.main()
