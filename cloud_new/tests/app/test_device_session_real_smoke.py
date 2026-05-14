from __future__ import annotations

import asyncio
import os
import unittest
import wave
from pathlib import Path
from typing import Callable

from cloud_new.app import DeviceSession
from cloud_new.clients.agent_client import create_agent_client_from_config_file, load_agent_client_config
from cloud_new.clients.asr_client import create_asr_client_from_config_file, load_asr_client_config
from cloud_new.clients.tts_client import create_tts_client_from_config_file, load_tts_client_config
from cloud_new.pipeline import VoicePipeline


REAL_SMOKE_ENV = "PIXEL_SOUL_SESSION_REAL_SMOKE"
MAIN_WAV_ENV = "PIXEL_SOUL_ASR_SMOKE_WAV"
CONTROL_WAV_ENV = "PIXEL_SOUL_SESSION_CONTROL_WAV"


def _real_smoke_enabled() -> bool:
    return os.environ.get(REAL_SMOKE_ENV) == "1"


class DeviceSessionRealSmokeTests(unittest.IsolatedAsyncioTestCase):
    async def asyncSetUp(self) -> None:
        if not _real_smoke_enabled():
            self.skipTest(f"set {REAL_SMOKE_ENV}=1 to run real app device session smoke")

    async def test_real_audio_turn_runs_asr_agent_tts_and_sends_pcm_chunk(self) -> None:
        bundle = await RealSessionBundle.create(require_asr=True)
        running: asyncio.Task[None] | None = None
        try:
            running = asyncio.create_task(bundle.session.run(connect_payload(trace_id="real-connect")))
            await wait_until(lambda: bundle.transport.has_json_type("connect_ack"))
            bundle.transport.push_json({"type": "hello", "cold_start_warmup": False, "trace_id": "real-start"})
            await wait_until(lambda: bundle.session.snapshot().active_session_id is not None)
            bundle.transport.push_json(audio_metadata_from_env(MAIN_WAV_ENV, trace_id="real-audio-1"))
            bundle.transport.push_binary(audio_bytes_from_env(MAIN_WAV_ENV))
            await wait_until(lambda: bool(bundle.transport.audio_chunk_jsons()) or bool(bundle.transport.error_codes()), timeout_s=120.0)

            chunks = bundle.transport.audio_chunk_jsons()
            self.assertEqual(bundle.transport.error_codes(), [])
            self.assertGreaterEqual(len(chunks), 1)
            self.assertTrue(bundle.transport.binary)
            self.assertTrue(all(chunk["audio_format"] == "pcm_s16le" for chunk in chunks))
            self.assertTrue(all(chunk["sample_rate"] == 16000 for chunk in chunks))
            self.assertTrue(all(chunk["kind"] == "reply" for chunk in chunks))
            self.assertIsNotNone(bundle.session.snapshot().active_session_id)
            self.assertIsNone(bundle.session.snapshot().current_turn_id)
        finally:
            await bundle.close(running)

    async def test_real_cold_wake_greeting_sends_wake_chunk(self) -> None:
        bundle = await RealSessionBundle.create(require_asr=False)
        running: asyncio.Task[None] | None = None
        try:
            running = asyncio.create_task(bundle.session.run(connect_payload(trace_id="real-connect")))
            await wait_until(lambda: bundle.transport.has_json_type("connect_ack"))
            bundle.transport.push_json({"type": "hello", "cold_start_warmup": True, "trace_id": "real-wake"})
            await wait_until(lambda: bool(bundle.transport.audio_chunk_jsons()) or bool(bundle.transport.error_codes()), timeout_s=120.0)

            chunks = bundle.transport.audio_chunk_jsons()
            self.assertEqual(bundle.transport.error_codes(), [])
            self.assertGreaterEqual(len(chunks), 1)
            self.assertTrue(all(chunk["kind"] == "wake_greeting" for chunk in chunks))
            self.assertIsNotNone(bundle.session.snapshot().active_session_id)
        finally:
            await bundle.close(running)

    async def test_real_control_audio_short_circuits_agent_tts(self) -> None:
        if not os.environ.get(CONTROL_WAV_ENV):
            self.skipTest(f"set {CONTROL_WAV_ENV} to a control-word wav, e.g. 下一首/停下")

        bundle = await RealSessionBundle.create(require_asr=True)
        running: asyncio.Task[None] | None = None
        try:
            running = asyncio.create_task(bundle.session.run(connect_payload(trace_id="real-connect")))
            await wait_until(lambda: bundle.transport.has_json_type("connect_ack"))
            bundle.transport.push_json({"type": "hello", "cold_start_warmup": False, "trace_id": "real-start"})
            await wait_until(lambda: bundle.session.snapshot().active_session_id is not None)
            bundle.transport.push_json(audio_metadata_from_env(CONTROL_WAV_ENV, trace_id="real-control"))
            bundle.transport.push_binary(audio_bytes_from_env(CONTROL_WAV_ENV))
            await wait_until(
                lambda: any(payload.get("event") == "device_control" for payload in bundle.transport.json) or bool(bundle.transport.error_codes()),
                timeout_s=120.0,
            )

            controls = [payload for payload in bundle.transport.json if payload.get("event") == "device_control"]
            self.assertEqual(bundle.transport.error_codes(), [])
            self.assertEqual(len(controls), 1)
            self.assertEqual(bundle.transport.audio_chunk_jsons(), [])
            self.assertIn(controls[0]["data"]["intent_type"], {"stop", "device_action", "empty"})
            self.assertIsNone(bundle.session.snapshot().current_turn_id)
        finally:
            await bundle.close(running)


class RealSessionBundle:
    def __init__(self, *, session: DeviceSession, transport: RecordingTransport, clients: list[object]) -> None:
        self.session = session
        self.transport = transport
        self._clients = clients

    @classmethod
    async def create(cls, *, require_asr: bool) -> RealSessionBundle:
        _require_real_configs(require_asr=require_asr)
        asr_client = create_asr_client_from_config_file() if require_asr else UnusedAsrClient()
        agent_client = create_agent_client_from_config_file()
        tts_client = create_tts_client_from_config_file()
        pipeline = VoicePipeline(asr_client=asr_client, agent_client=agent_client, tts_client=tts_client)
        transport = RecordingTransport()
        session = DeviceSession(device_id="real-smoke-device", pipeline=pipeline, transport=transport)
        return cls(session=session, transport=transport, clients=[asr_client, agent_client, tts_client])

    async def close(self, running: asyncio.Task[None] | None = None) -> None:
        await self.session.close()
        if running is not None:
            await running
        for client in self._clients:
            close = getattr(client, "close", None)
            if close is None:
                continue
            result = close()
            if hasattr(result, "__await__"):
                await result


class RecordingTransport:
    def __init__(self) -> None:
        self.json: list[dict[str, object]] = []
        self.binary: list[bytes] = []
        self._json_in: asyncio.Queue[dict[str, object] | None] = asyncio.Queue()
        self._binary_in: asyncio.Queue[bytes | None] = asyncio.Queue()

    def push_json(self, payload: dict[str, object]) -> None:
        self._json_in.put_nowait(payload)

    def push_binary(self, payload: bytes) -> None:
        self._binary_in.put_nowait(payload)

    async def recv_json(self, timeout_s: float | None = None) -> dict[str, object]:
        if timeout_s is None:
            payload = await self._json_in.get()
        else:
            payload = await asyncio.wait_for(self._json_in.get(), timeout=timeout_s)
        if payload is None:
            raise EOFError("websocket closed")
        return payload

    async def recv_binary(self) -> bytes:
        payload = await self._binary_in.get()
        if payload is None:
            raise EOFError("websocket closed")
        return payload

    async def send_json(self, payload: dict[str, object]) -> None:
        self.json.append(payload)

    async def send_binary(self, payload: bytes) -> None:
        self.binary.append(payload)

    async def close(self) -> None:
        self._json_in.put_nowait(None)
        self._binary_in.put_nowait(None)

    def audio_chunk_jsons(self) -> list[dict[str, object]]:
        return [payload for payload in self.json if payload.get("type") == "audio_chunk"]

    def error_codes(self) -> list[object]:
        return [payload["code"] for payload in self.json if payload.get("type") == "error"]

    def has_json_type(self, message_type: str) -> bool:
        return any(payload.get("type") == message_type for payload in self.json)


class UnusedAsrClient:
    async def transcribe(self, request: object) -> object:
        raise AssertionError("ASR should not be called in this wake-only smoke")


def _require_real_configs(*, require_asr: bool) -> None:
    asr_config = load_asr_client_config() if require_asr else None
    agent_config = load_agent_client_config()
    tts_config = load_tts_client_config()
    if asr_config is not None and asr_config.provider.strip().lower() in {"mock", "mock_asr", "mock-asr"}:
        raise unittest.SkipTest("ASR config must use a real provider")
    if agent_config.provider.strip().lower() in {"mock", "mock_agent", "mock-agent"}:
        raise unittest.SkipTest("Agent config must use a real provider")
    if tts_config.provider.strip().lower() in {"mock", "mock_tts", "mock-tts"}:
        raise unittest.SkipTest("TTS config must use a real provider")


def audio_bytes_from_env(env_name: str) -> bytes:
    return audio_path_from_env(env_name).read_bytes()


def audio_metadata_from_env(env_name: str, *, trace_id: str) -> dict[str, object]:
    path = audio_path_from_env(env_name)
    with wave.open(str(path), "rb") as wav:
        frames = wav.getnframes()
        sample_rate = wav.getframerate()
        duration_ms = int(frames * 1000 / sample_rate) if sample_rate else None
        return {
            "type": "audio",
            "trace_id": trace_id,
            "audio_format": "wav",
            "sample_rate": sample_rate,
            "channels": wav.getnchannels(),
            "bits_per_sample": wav.getsampwidth() * 8,
            "actual_bytes": path.stat().st_size,
            "duration_ms": duration_ms,
        }


def connect_payload(*, trace_id: str) -> dict[str, object]:
    return {
        "type": "connect",
        "device_id": "real-smoke-device",
        "trace_id": trace_id,
        "audio_config": {
            "input_audio_format": "wav",
            "output_audio_format": "pcm_s16le",
            "sample_rate": 16000,
            "channels": 1,
            "bits_per_sample": 16,
        },
    }


def audio_path_from_env(env_name: str) -> Path:
    raw_path = os.environ.get(env_name)
    if not raw_path:
        raise unittest.SkipTest(f"{env_name} is required for real session smoke")
    path = Path(raw_path)
    if not path.is_file():
        raise AssertionError(f"smoke audio not found: {path}")
    return path


async def wait_until(predicate: Callable[[], bool], *, timeout_s: float = 1.0) -> None:
    import asyncio

    loop = asyncio.get_running_loop()
    deadline = loop.time() + timeout_s
    while loop.time() < deadline:
        if predicate():
            return
        await asyncio.sleep(0.05)
    raise AssertionError("condition was not reached before timeout")


if __name__ == "__main__":
    unittest.main()
