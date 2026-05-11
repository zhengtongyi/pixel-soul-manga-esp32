import asyncio
import json
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))

from app.ws_media_gateway import WebSocketMediaGateway
from audio import normalize_to_pcm_s16le
from clients.agent_client.types import AgentRunResult
from clients.asr_client.types import AsrTranscriptionResult
from clients.tts_client.types import TtsSynthesisResult
from common import DeviceRegistry
from session import SessionAudioRequest, SessionManager, SessionStartRequest
from session.events import RecordingEventSink


class FakeAsrClient:
    def transcribe(self, audio_ref, **kwargs):
        return AsrTranscriptionResult("completed", "明天去哪里玩", "zh-CN", 1000, [], None)


class FakeAgentClient:
    def run_streaming(self, task, workspace, **kwargs):
        yield {"delta": "我在。", "first_token_ms": 1.0}
        yield {"done": True, "full_text": "我在。", "done_ms": 2.0, "first_token_ms": 1.0}

    def run(self, task, workspace, **kwargs):
        return AgentRunResult("completed", "我在。", [], None, {})


class FakeTtsClient:
    def synthesize(self, text, **kwargs):
        return TtsSynthesisResult("completed", "mock://tts/reply.wav", "wav", 100, None)


class CloudV04DeviceWsTest(unittest.TestCase):
    def test_mock_tts_normalizer_returns_pcm_metadata_without_audio_url_download(self):
        with tempfile.TemporaryDirectory() as tmp:
            normalized = normalize_to_pcm_s16le("mock://tts/reply.wav", Path(tmp) / "reply.pcm")

            self.assertEqual(normalized.audio_format, "pcm_s16le")
            self.assertEqual(normalized.sample_rate, 16000)
            self.assertEqual(normalized.channels, 1)
            self.assertEqual(normalized.bits_per_sample, 16)
            self.assertEqual(normalized.bytes, len(normalized.pcm_bytes))
            self.assertTrue(normalized.original_path.is_file())

    def test_ws_device_hello_without_device_id_gets_config_offer(self):
        async def run_case():
            with tempfile.TemporaryDirectory() as tmp:
                gateway = WebSocketMediaGateway(device_registry=DeviceRegistry(Path(tmp) / "registry.jsonl"))
                connection = FakeWsConnection()
                await gateway.register("__pending__:1", connection)
                device_id = await gateway.handle_message("__pending__:1", {
                    "type": "device_hello",
                    "config": {"audio_format": {"format": "pcm_s16le"}},
                }, connection)

                self.assertTrue(device_id.startswith("dev_"))
                payload = json.loads(connection.messages[-1])
                self.assertEqual(payload["type"], "config_offer")
                self.assertTrue(payload["data"]["transport"]["binary_downlink"])

        asyncio.run(run_case())

    def test_session_audio_sends_tts_chunk_begin_binary_and_end(self):
        sink = RecordingEventSink()
        manager = SessionManager(
            FakeAgentClient(),
            asr_client=FakeAsrClient(),
            tts_client=FakeTtsClient(),
            event_sink=sink,
        )
        started = manager.start_session(SessionStartRequest(device_id="dev-v04"))
        request = SessionAudioRequest(
            audio_ref="/tmp/input.wav",
            workspace="/workspace/project",
            device_id="dev-v04",
            session_id=started["data"]["session_id"],
            metadata={"source": "test"},
        )

        response = manager.handle_audio(request)

        self.assertTrue(response["ok"])
        self.assertEqual(response["data"]["state"], "idle")
        self.assertEqual(response["data"]["device_state_hint"], "listening")
        self.assertEqual(len(sink.binary_payloads), 1)
        event_types = [event.type for event in sink.events]
        self.assertIn("tts_chunk_begin", event_types)
        self.assertIn("tts_chunk_end", event_types)
        self.assertNotIn("speaking", [event.data.get("state") for event in sink.events])
        begin = next(event for event in sink.events if event.type == "tts_chunk_begin")
        self.assertNotIn("audio_url", begin.data)
        self.assertNotIn("tts_original_path", begin.data)
        self.assertEqual(begin.data["audio_format"], "pcm_s16le")

    def test_pcm_upload_rejects_non_sample_aligned_file(self):
        with tempfile.TemporaryDirectory() as tmp:
            bad_pcm = Path(tmp) / "bad.pcm"
            bad_pcm.write_bytes(b"\x00")
            manager = SessionManager(
                FakeAgentClient(),
                asr_client=FakeAsrClient(),
                tts_client=FakeTtsClient(),
            )
            started = manager.start_session(SessionStartRequest(device_id="dev-bad-pcm"))
            request = SessionAudioRequest(
                audio_ref=str(bad_pcm),
                workspace="/workspace/project",
                device_id="dev-bad-pcm",
                session_id=started["data"]["session_id"],
                metadata={
                    "audio_format": {
                        "format": "pcm_s16le",
                        "sample_rate": 16000,
                        "channels": 1,
                    }
                },
            )

            response = manager.handle_audio(request)

            self.assertFalse(response["ok"])
            self.assertEqual(response["error"]["code"], "AUDIO_INVALID_ALIGNMENT")

    def test_warmup_runs_once_inside_cold_start_window(self):
        manager = SessionManager(
            FakeAgentClient(),
            asr_client=FakeAsrClient(),
            tts_client=FakeTtsClient(),
        )

        first = manager.warmup_device("dev-warmup")
        second = manager.warmup_device("dev-warmup")

        self.assertTrue(first["ok"])
        self.assertFalse(first["skipped"])
        self.assertEqual(first["bytes"], 3200)
        self.assertTrue(second["ok"])
        self.assertTrue(second["skipped"])


class FakeWsConnection:
    def __init__(self):
        self.messages = []

    async def send(self, payload):
        self.messages.append(payload)


if __name__ == "__main__":
    unittest.main()
