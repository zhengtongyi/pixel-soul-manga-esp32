from __future__ import annotations

import asyncio
import unittest
from typing import Callable

from cloud_new.app import DeviceAudioConfig, DeviceSession
from cloud_new.pipeline import AudioTurnInput, PipelineAudioChunk, PipelineError, derive_agent_session_key


class DeviceSessionAppTests(unittest.IsolatedAsyncioTestCase):
    async def test_connect_ack_uses_bound_audio_config(self) -> None:
        transport = FakeTransport()
        pipeline = FakePipeline()
        session = DeviceSession(
            device_id="dev",
            pipeline=pipeline,
            transport=transport,
            audio_config=DeviceAudioConfig(input_audio_format="wav"),
        )

        running = asyncio.create_task(session.run(connect_payload(trace_id="t")))
        await wait_until(lambda: len(transport.json) >= 1)

        self.assertEqual(transport.json[0]["type"], "connect_ack")
        self.assertEqual(transport.json[0]["audio_config"]["input_audio_format"], "wav")
        self.assertIsNone(session.snapshot().active_session_id)
        self.assertEqual(pipeline.wake_calls, 0)
        await close_session(session, running)

    async def test_connect_failure_closes_connection(self) -> None:
        transport = FakeTransport()
        session = DeviceSession(device_id="dev", pipeline=FakePipeline(), transport=transport)

        await session.run({"type": "connect", "device_id": "other"})

        self.assertEqual(error_codes(transport), ["device_id_mismatch"])
        self.assertTrue(transport.closed)
        self.assertIsNone(session.snapshot().active_session_id)

    async def test_hello_starts_once_and_sends_wake_audio(self) -> None:
        transport = FakeTransport()
        pipeline = FakePipeline(wake_chunks=[audio_chunk(kind="wake_greeting", text="hi")])
        session = DeviceSession(device_id="dev", pipeline=pipeline, transport=transport)
        running = asyncio.create_task(session.run(connect_payload()))
        await wait_until(lambda: len(transport.json) >= 1)

        transport.push_json({"type": "hello", "cold_start_warmup": True, "trace_id": "wake"})
        await wait_until(lambda: len(transport.json) >= 4)
        transport.push_json({"type": "hello", "cold_start_warmup": True, "trace_id": "dup"})
        await wait_until(lambda: len(transport.json) >= 5)

        self.assertEqual(pipeline.wake_calls, 1)
        self.assertEqual(json_types(transport), ["connect_ack", "event", "hello_ack", "audio_chunk", "hello_ack"])
        self.assertEqual(transport.json[3]["kind"], "wake_greeting")
        self.assertEqual(transport.binary, [b"\x00\x00"])
        self.assertFalse(transport.json[4]["started"])
        await close_session(session, running)

    async def test_audio_turn_sends_audio_chunk_and_binary(self) -> None:
        transport = FakeTransport()
        pipeline = FakePipeline(transcript="hello", text_chunks=[audio_chunk(kind="reply", text="ok")])
        session = DeviceSession(device_id="dev", pipeline=pipeline, transport=transport)
        running = asyncio.create_task(session.run(connect_payload()))
        await wait_until(lambda: len(transport.json) >= 1)

        transport.push_json({"type": "hello", "cold_start_warmup": False})
        await wait_until(lambda: len(transport.json) >= 3)
        session_id = session.snapshot().active_session_id
        agent_key = derive_agent_session_key("dev", session_id or "")

        transport.push_json(audio_metadata(trace_id="turn"))
        transport.push_binary(b"\x00\x00")
        await wait_until(lambda: len(transport.binary) >= 1)

        self.assertEqual(pipeline.transcribe_calls, 1)
        self.assertEqual(pipeline.text_calls, 1)
        self.assertEqual(transport.json[-1]["type"], "audio_chunk")
        self.assertEqual(transport.json[-1]["session_id"], session_id)
        self.assertEqual(transport.json[-1]["text"], "ok")
        self.assertEqual(transport.binary[-1], b"\x00\x00")
        self.assertNotIn(agent_key, repr(transport.json))
        await close_session(session, running)

    async def test_control_only_sends_device_control_without_tts(self) -> None:
        transport = FakeTransport()
        pipeline = FakePipeline(transcript="stop", text_chunks=[audio_chunk(kind="reply", text="unused")])
        session = DeviceSession(device_id="dev", pipeline=pipeline, transport=transport)
        running = asyncio.create_task(session.run(connect_payload()))
        await wait_until(lambda: len(transport.json) >= 1)

        transport.push_json({"type": "hello", "cold_start_warmup": False})
        await wait_until(lambda: len(transport.json) >= 3)
        transport.push_json(audio_metadata())
        transport.push_binary(b"\x00\x00")
        await wait_until(lambda: any(payload.get("event") == "device_control" for payload in transport.json))

        self.assertEqual(pipeline.transcribe_calls, 1)
        self.assertEqual(pipeline.text_calls, 0)
        control = transport.json[-1]
        self.assertEqual(control["event"], "device_control")
        self.assertEqual(control["data"]["intent_type"], "stop")
        self.assertEqual(transport.binary, [])
        await close_session(session, running)

    async def test_audio_before_hello_returns_error_without_pipeline_call(self) -> None:
        transport = FakeTransport()
        pipeline = FakePipeline()
        session = DeviceSession(device_id="dev", pipeline=pipeline, transport=transport)
        running = asyncio.create_task(session.run(connect_payload()))
        await wait_until(lambda: len(transport.json) >= 1)

        transport.push_json(audio_metadata())
        transport.push_binary(b"\x00\x00")
        await wait_until(lambda: error_codes(transport) == ["session_not_started"])

        self.assertEqual(pipeline.transcribe_calls, 0)
        await close_session(session, running)

    async def test_invalid_audio_metadata_returns_protocol_error(self) -> None:
        transport = FakeTransport()
        pipeline = FakePipeline()
        session = DeviceSession(device_id="dev", pipeline=pipeline, transport=transport)
        running = asyncio.create_task(session.run(connect_payload()))
        await wait_until(lambda: len(transport.json) >= 1)

        transport.push_json({"type": "hello", "cold_start_warmup": False})
        await wait_until(lambda: len(transport.json) >= 3)
        transport.push_json(audio_metadata(actual_bytes=3))
        transport.push_binary(b"\x00\x00")
        await wait_until(lambda: error_codes(transport) == ["invalid_audio_metadata"])

        self.assertEqual(pipeline.transcribe_calls, 0)
        await close_session(session, running)

    async def test_bool_audio_number_is_invalid_metadata(self) -> None:
        transport = FakeTransport()
        pipeline = FakePipeline()
        session = DeviceSession(device_id="dev", pipeline=pipeline, transport=transport)
        running = asyncio.create_task(session.run(connect_payload()))
        await wait_until(lambda: len(transport.json) >= 1)

        transport.push_json({"type": "hello", "cold_start_warmup": False})
        await wait_until(lambda: len(transport.json) >= 3)
        metadata = audio_metadata()
        metadata["sample_rate"] = True
        transport.push_json(metadata)
        transport.push_binary(b"\x00\x00")
        await wait_until(lambda: error_codes(transport) == ["invalid_audio_metadata"])

        self.assertEqual(pipeline.transcribe_calls, 0)
        await close_session(session, running)

    async def test_audio_metadata_must_match_bound_audio_config(self) -> None:
        cases = [
            ("audio_format", "wav"),
            ("sample_rate", 48000),
            ("channels", 2),
            ("bits_per_sample", 24),
        ]

        for field, value in cases:
            with self.subTest(field=field):
                transport = FakeTransport()
                pipeline = FakePipeline()
                session = DeviceSession(device_id="dev", pipeline=pipeline, transport=transport)
                running = asyncio.create_task(session.run(connect_payload()))
                await wait_until(lambda: len(transport.json) >= 1)

                transport.push_json({"type": "hello", "cold_start_warmup": False})
                await wait_until(lambda: len(transport.json) >= 3)
                metadata = audio_metadata()
                metadata[field] = value
                transport.push_json(metadata)
                transport.push_binary(b"\x00\x00")
                await wait_until(lambda: error_codes(transport) == ["invalid_audio_metadata"])

                self.assertEqual(pipeline.transcribe_calls, 0)
                await close_session(session, running)

    async def test_pipeline_error_sends_error_and_keeps_session_active(self) -> None:
        transport = FakeTransport()
        pipeline = FakePipeline(transcribe_error=PipelineError("asr_failed", "bad audio"))
        session = DeviceSession(device_id="dev", pipeline=pipeline, transport=transport)
        running = asyncio.create_task(session.run(connect_payload()))
        await wait_until(lambda: len(transport.json) >= 1)

        transport.push_json({"type": "hello", "cold_start_warmup": False})
        await wait_until(lambda: len(transport.json) >= 3)
        transport.push_json(audio_metadata())
        transport.push_binary(b"\x00\x00")
        await wait_until(lambda: error_codes(transport) == ["asr_failed"])

        self.assertIsNotNone(session.snapshot().active_session_id)
        self.assertIsNone(session.snapshot().current_turn_id)
        await close_session(session, running)

    async def test_end_clears_session(self) -> None:
        transport = FakeTransport()
        session = DeviceSession(device_id="dev", pipeline=FakePipeline(), transport=transport)
        running = asyncio.create_task(session.run(connect_payload()))
        await wait_until(lambda: len(transport.json) >= 1)

        transport.push_json({"type": "hello", "cold_start_warmup": False})
        await wait_until(lambda: len(transport.json) >= 3)
        transport.push_json({"type": "end", "trace_id": "bye"})
        await wait_until(lambda: transport.json[-1].get("event") == "session_ended")
        await wait_until(lambda: running.done())

        self.assertIsNone(session.snapshot().active_session_id)
        self.assertIsNone(session.snapshot().current_turn_id)
        self.assertTrue(transport.closed)

    async def test_close_drops_late_turn_audio_chunk(self) -> None:
        transport = FakeTransport()
        pipeline = BlockingTextPipeline(transcript="hello")
        session = DeviceSession(device_id="dev", pipeline=pipeline, transport=transport)
        running = asyncio.create_task(session.run(connect_payload()))
        await wait_until(lambda: len(transport.json) >= 1)

        transport.push_json({"type": "hello", "cold_start_warmup": False})
        await wait_until(lambda: len(transport.json) >= 3)
        transport.push_json(audio_metadata())
        transport.push_binary(b"\x00\x00")
        await wait_until(lambda: pipeline.text_started.is_set())

        await session.close()
        pipeline.release.set()
        await running

        self.assertTrue(pipeline.cancel_requested)
        self.assertEqual([payload.get("type") for payload in transport.json].count("audio_chunk"), 0)

    async def test_audio_while_voice_worker_busy_returns_busy(self) -> None:
        transport = FakeTransport()
        pipeline = BlockingTextPipeline(transcript="hello")
        session = DeviceSession(device_id="dev", pipeline=pipeline, transport=transport)
        running = asyncio.create_task(session.run(connect_payload()))
        await wait_until(lambda: len(transport.json) >= 1)

        transport.push_json({"type": "hello", "cold_start_warmup": False})
        await wait_until(lambda: len(transport.json) >= 3)
        transport.push_json(audio_metadata(trace_id="first"))
        transport.push_binary(b"\x00\x00")
        await wait_until(lambda: pipeline.text_started.is_set())

        transport.push_json(audio_metadata(trace_id="second"))
        transport.push_binary(b"\x00\x00")
        await wait_until(lambda: "voice_pipeline_busy" in error_codes(transport))

        self.assertEqual(pipeline.text_calls, 1)
        await close_session(session, running)

    async def test_end_during_audio_turn_cancels_worker_and_closes(self) -> None:
        transport = FakeTransport()
        pipeline = BlockingTextPipeline(transcript="hello")
        session = DeviceSession(device_id="dev", pipeline=pipeline, transport=transport)
        running = asyncio.create_task(session.run(connect_payload()))
        await wait_until(lambda: len(transport.json) >= 1)

        transport.push_json({"type": "hello", "cold_start_warmup": False})
        await wait_until(lambda: len(transport.json) >= 3)
        transport.push_json(audio_metadata())
        transport.push_binary(b"\x00\x00")
        await wait_until(lambda: pipeline.text_started.is_set())

        transport.push_json({"type": "end", "trace_id": "bye"})
        await wait_until(lambda: running.done())

        self.assertTrue(pipeline.cancel_requested)
        self.assertTrue(transport.closed)
        self.assertEqual([payload.get("type") for payload in transport.json].count("audio_chunk"), 0)

    async def test_idle_timeout_closes_connection(self) -> None:
        transport = FakeTransport()
        session = DeviceSession(device_id="dev", pipeline=FakePipeline(), transport=transport, idle_timeout_s=0.01)

        await session.run(connect_payload())

        self.assertIn("device_idle_timeout", error_codes(transport))
        self.assertTrue(transport.closed)


class FakeTransport:
    def __init__(self) -> None:
        self.json: list[dict[str, object]] = []
        self.binary: list[bytes] = []
        self.closed = False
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
        if self.closed:
            return
        self.closed = True
        self._json_in.put_nowait(None)
        self._binary_in.put_nowait(None)


class FakePipeline:
    def __init__(
        self,
        *,
        transcript: str = "hello",
        transcribe_error: PipelineError | None = None,
        text_chunks: list[PipelineAudioChunk] | None = None,
        wake_chunks: list[PipelineAudioChunk] | None = None,
        text_error: PipelineError | None = None,
        wake_error: PipelineError | None = None,
    ) -> None:
        self.transcript = transcript
        self.transcribe_error = transcribe_error
        self.text_chunks = text_chunks or []
        self.wake_chunks = wake_chunks or []
        self.text_error = text_error
        self.wake_error = wake_error
        self.transcribe_calls = 0
        self.text_calls = 0
        self.wake_calls = 0
        self.cancel_requested = False

    def set_cancel_requested(self, cancel_requested: bool = True) -> None:
        self.cancel_requested = cancel_requested

    async def transcribe_audio(self, audio: AudioTurnInput) -> str:
        self.transcribe_calls += 1
        if self.transcribe_error:
            raise self.transcribe_error
        return self.transcript

    async def run_text_turn(self, **kwargs: object) -> None:
        self.text_calls += 1
        if self.text_error:
            raise self.text_error
        send_chunk = kwargs["send_chunk"]
        for chunk in self.text_chunks:
            await send_chunk(chunk)  # type: ignore[misc]

    async def run_wake_turn(self, **kwargs: object) -> None:
        self.wake_calls += 1
        if self.wake_error:
            raise self.wake_error
        send_chunk = kwargs["send_chunk"]
        for chunk in self.wake_chunks:
            await send_chunk(chunk)  # type: ignore[misc]


class BlockingTextPipeline(FakePipeline):
    def __init__(self, *, transcript: str) -> None:
        super().__init__(transcript=transcript)
        self.text_started = asyncio.Event()
        self.release = asyncio.Event()

    async def run_text_turn(self, **kwargs: object) -> None:
        self.text_calls += 1
        self.text_started.set()
        await self.release.wait()
        await kwargs["send_chunk"](audio_chunk(kind="reply", text="late"))  # type: ignore[misc]


async def close_session(session: DeviceSession, running: asyncio.Task[None]) -> None:
    await session.close()
    await running


def connect_payload(*, trace_id: str = "trace") -> dict[str, object]:
    return {
        "type": "connect",
        "device_id": "dev",
        "trace_id": trace_id,
        "audio_config": {
            "input_audio_format": "pcm_s16le",
            "output_audio_format": "pcm_s16le",
            "sample_rate": 16000,
            "channels": 1,
            "bits_per_sample": 16,
        },
    }


def audio_metadata(*, trace_id: str = "trace", actual_bytes: int = 2) -> dict[str, object]:
    return {
        "type": "audio",
        "trace_id": trace_id,
        "audio_format": "pcm_s16le",
        "sample_rate": 16000,
        "channels": 1,
        "bits_per_sample": 16,
        "actual_bytes": actual_bytes,
        "duration_ms": 1,
    }


def audio_chunk(*, kind: str, text: str) -> PipelineAudioChunk:
    return PipelineAudioChunk(
        kind=kind,
        text=text,
        chunk_index=1,
        pcm_bytes=b"\x00\x00",
        audio_format="pcm_s16le",
        sample_rate=16000,
        channels=1,
        bits_per_sample=16,
        duration_ms=1,
    )


def json_types(transport: FakeTransport) -> list[object]:
    return [payload["type"] for payload in transport.json]


def error_codes(transport: FakeTransport) -> list[object]:
    return [payload["code"] for payload in transport.json if payload.get("type") == "error"]


async def wait_until(predicate: Callable[[], bool], *, timeout_s: float = 1.0) -> None:
    loop = asyncio.get_running_loop()
    deadline = loop.time() + timeout_s
    while loop.time() < deadline:
        if predicate():
            return
        await asyncio.sleep(0.01)
    raise AssertionError("condition was not reached before timeout")


if __name__ == "__main__":
    unittest.main()
