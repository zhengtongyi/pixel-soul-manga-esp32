import sys
import threading
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))

from clients.agent_client.types import AgentRunResult
from clients.asr_client.types import AsrTranscriptionResult
from clients.tts_client.types import TtsSynthesisResult
from session import SessionAudioRequest, SessionManager


class FakeAsrClient:
    def __init__(self):
        self.calls = []

    def transcribe(self, audio_ref, **kwargs):
        self.calls.append({"audio_ref": audio_ref, **kwargs})
        return AsrTranscriptionResult("completed", f"transcribed: {audio_ref}", "zh-CN", 3200, [], None)


class FailingAsrClient:
    def transcribe(self, audio_ref, **kwargs):
        raise RuntimeError("ASR service unavailable")


class EmptyAsrClient:
    def transcribe(self, audio_ref, **kwargs):
        return AsrTranscriptionResult("completed", "", None, None, [], None)


class FakeAgentClient:
    def __init__(self, summary=None):
        self.calls = []
        self.summary = summary

    def run(self, task, workspace, **kwargs):
        self.calls.append({"task": task, "workspace": workspace, **kwargs})
        summary = self.summary if self.summary is not None else f"agent reply to: {task}"
        return AgentRunResult("completed", summary, [], "mock-log", {"agent_http_ttfb_ms": 234.5, "agent_response_bytes": 512})


class FakeTtsClient:
    def __init__(self):
        self.calls = []

    def synthesize(self, text, **kwargs):
        self.calls.append({"text": text, **kwargs})
        return TtsSynthesisResult("completed", f"mock://tts/{hash(text)}.mp3", "mp3", 1800, None)


class FailingTtsClient:
    def synthesize(self, text, **kwargs):
        raise RuntimeError("TTS service unavailable")


class BlockingAsrClient:
    def __init__(self):
        self.entered = threading.Event()
        self.release = threading.Event()

    def transcribe(self, audio_ref, **kwargs):
        self.entered.set()
        self.release.wait(timeout=2)
        return AsrTranscriptionResult("completed", f"transcribed: {audio_ref}", "zh-CN", 3200, [], None)


class SessionAudioTest(unittest.TestCase):
    def audio_request(self, **overrides):
        values = {
            "audio_ref": "/tmp/audio.wav",
            "workspace": "/workspace/project",
            "user_id": "user-1",
            "device_id": "esp32-001",
            "session_id": "conv-1",
            "model": "qwen3.6-flash",
            "metadata": {"locale": "zh-CN"},
            "timeout_ms": 30000,
        }
        values.update(overrides)
        return SessionAudioRequest(**values)

    def test_full_audio_pipeline_returns_success_envelope(self):
        asr = FakeAsrClient()
        agent = FakeAgentClient()
        tts = FakeTtsClient()
        manager = SessionManager(agent, asr_client=asr, tts_client=tts)

        response = manager.handle_audio(self.audio_request())

        self.assertTrue(response["ok"])
        self.assertIsNone(response["error"])
        self.assertTrue(response["trace_id"])
        data = response["data"]
        self.assertEqual(data["session_id"], "conv-1")
        self.assertEqual(data["status"], "completed")
        self.assertEqual(data["asr_text"], "transcribed: /tmp/audio.wav")
        self.assertEqual(data["agent_summary"], "agent reply to: transcribed: /tmp/audio.wav")
        self.assertEqual(data["reply_text"], "agent reply to: transcribed: /tmp/audio.wav")
        self.assertIn("mock://tts/", data["tts_audio_url"])
        self.assertEqual(data["tts_format"], "mp3")
        self.assertEqual(data["asr_details"]["language"], "zh-CN")
        self.assertEqual(data["asr_details"]["duration_ms"], 3200)
        self.assertIn("agent_ms", data["timing_ms"])
        self.assertIn("reply_build_ms", data["timing_ms"])
        self.assertEqual(data["timing_ms"]["agent_http_ttfb_ms"], 234.5)
        self.assertEqual(data["timing_ms"]["agent_response_bytes"], 512)

    def test_tts_uses_built_reply_text_not_raw_agent_summary(self):
        asr = FakeAsrClient()
        agent = FakeAgentClient(summary="hello **city** https://example.com file:///tmp/a.wav mock://tts/1.mp3")
        tts = FakeTtsClient()
        manager = SessionManager(agent, asr_client=asr, tts_client=tts)

        response = manager.handle_audio(self.audio_request())

        self.assertTrue(response["ok"])
        data = response["data"]
        self.assertEqual(data["agent_summary"], "hello **city** https://example.com file:///tmp/a.wav mock://tts/1.mp3")
        self.assertEqual(data["reply_text"], "hello city")
        self.assertEqual(tts.calls[0]["text"], "hello city")
        self.assertEqual(data["tts_chunks"][0]["text"], "hello city")
        self.assertEqual(data["reply_transform"]["transform_type"], "clean_only")

    def test_asr_failure_shortcuts_with_asr_failed(self):
        manager = SessionManager(FakeAgentClient(), asr_client=FailingAsrClient(), tts_client=FakeTtsClient())

        response = manager.handle_audio(self.audio_request())

        self.assertFalse(response["ok"])
        self.assertEqual(response["error"]["code"], "ASR_FAILED")

    def test_asr_empty_text_returns_asr_failed(self):
        manager = SessionManager(FakeAgentClient(), asr_client=EmptyAsrClient(), tts_client=FakeTtsClient())

        response = manager.handle_audio(self.audio_request())

        self.assertFalse(response["ok"])
        self.assertEqual(response["error"]["code"], "ASR_FAILED")

    def test_tts_failure_returns_tts_failed(self):
        manager = SessionManager(FakeAgentClient(), asr_client=FakeAsrClient(), tts_client=FailingTtsClient())

        response = manager.handle_audio(self.audio_request())

        self.assertFalse(response["ok"])
        self.assertEqual(response["error"]["code"], "TTS_FAILED")

    def test_missing_asr_tts_clients_returns_missing_resource(self):
        manager = SessionManager(FakeAgentClient())

        response = manager.handle_audio(self.audio_request())

        self.assertFalse(response["ok"])
        self.assertEqual(response["error"]["code"], "MISSING_RESOURCE")

    def test_explicit_task_overrides_asr_text(self):
        asr = FakeAsrClient()
        agent = FakeAgentClient()
        manager = SessionManager(agent, asr_client=asr, tts_client=FakeTtsClient())

        response = manager.handle_audio(self.audio_request(task="手动任务"))

        self.assertTrue(response["ok"])
        self.assertEqual(response["data"]["asr_text"], "transcribed: /tmp/audio.wav")
        self.assertEqual(response["data"]["agent_summary"], "agent reply to: 手动任务")

    def test_generates_session_id_when_missing(self):
        manager = SessionManager(FakeAgentClient(), asr_client=FakeAsrClient(), tts_client=FakeTtsClient())

        response = manager.handle_audio(self.audio_request(session_id=None))

        data = response["data"]
        self.assertTrue(data["session_id"])

    def test_different_devices_run_independently_audio(self):
        asr = BlockingAsrClient()
        agent = FakeAgentClient()
        manager = SessionManager(agent, asr_client=asr, tts_client=FakeTtsClient(), lock_timeout_seconds=0.0)
        holder = {}

        thread = threading.Thread(
            target=lambda: holder.update(response=manager.handle_audio(self.audio_request(device_id="esp32-001"))),
            daemon=True,
        )
        thread.start()
        self.assertTrue(asr.entered.wait(timeout=2))

        # Different device proceeds independently
        response = manager.handle_audio(self.audio_request(device_id="esp32-002"))

        self.assertTrue(response["ok"])
        self.assertEqual(response["data"]["agent_summary"], "agent reply to: transcribed: /tmp/audio.wav")
        asr.release.set()
        thread.join(timeout=2)
        self.assertTrue(holder["response"]["ok"])

    def test_audio_request_invalid_fields(self):
        manager = SessionManager(FakeAgentClient(), asr_client=FakeAsrClient(), tts_client=FakeTtsClient())

        response = manager.handle_audio(self.audio_request(audio_ref=""))

        self.assertFalse(response["ok"])
        self.assertEqual(response["error"]["code"], "INVALID_REQUEST")

    def test_cancel_device_terminates_audio_pipeline(self):
        """External cancel terminates the audio pipeline at next checkpoint."""
        asr = BlockingAsrClient()
        agent = FakeAgentClient()
        manager = SessionManager(agent, asr_client=asr, tts_client=FakeTtsClient(), lock_timeout_seconds=0.0)
        holder = {}

        thread = threading.Thread(
            target=lambda: holder.update(response=manager.handle_audio(self.audio_request(device_id="esp32-001"))),
            daemon=True,
        )
        thread.start()
        self.assertTrue(asr.entered.wait(timeout=2))

        # Attempt another request on same device — auto-cancels old task
        manager.cancel_device("esp32-001")
        asr.release.set()
        thread.join(timeout=2)

        # Old task should return cancelled with partial ASR result
        result = holder["response"]
        self.assertTrue(result["ok"])
        self.assertEqual(result["data"]["status"], "cancelled")
        self.assertIn("transcribed:", result["data"]["asr_text"])
        self.assertEqual(result["data"]["agent_summary"], "")
        self.assertEqual(result["data"]["tts_audio_url"], "")

    def test_device_status_reflects_pipeline_progress(self):
        """Device status reveals current execution stage."""
        asr = BlockingAsrClient()
        manager = SessionManager(FakeAgentClient(), asr_client=asr, tts_client=FakeTtsClient(), lock_timeout_seconds=0.0)

        self.assertEqual(manager.device_status("esp32-001"), "unknown")

        thread = threading.Thread(
            target=lambda: manager.handle_audio(self.audio_request(device_id="esp32-001")),
            daemon=True,
        )
        thread.start()
        self.assertTrue(asr.entered.wait(timeout=2))

        # ASR is blocking — status should be "transcribing"
        self.assertEqual(manager.device_status("esp32-001"), "transcribing")

        manager.cancel_device("esp32-001")
        self.assertEqual(manager.device_status("esp32-001"), "cancelling")

        asr.release.set()
        thread.join(timeout=2)
        self.assertEqual(manager.device_status("esp32-001"), "cancelling")


if __name__ == "__main__":
    unittest.main()
