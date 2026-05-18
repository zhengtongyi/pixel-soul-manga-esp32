from __future__ import annotations

import asyncio
import io
import unittest
import wave
from collections.abc import AsyncIterator, Callable

from cloud_new.app import create_gateway
from cloud_new.clients.agent_client import AgentRequest, AgentResult, AgentStreamEvent
from cloud_new.clients.asr_client import AsrProviderInfo, AsrRequest, AsrResult, AsrTiming
from cloud_new.clients.tts_client import TtsAudioRef, TtsProviderInfo, TtsRequest, TtsResult, TtsTiming
from cloud_new.pipeline import derive_agent_session_key


SESSION_ID = "sess_app_1"
TURN_ID = "turn_app_1"


class AppIntegrationTests(unittest.IsolatedAsyncioTestCase):
    async def test_cold_start_warmup_sends_wake_greeting_chunk(self) -> None:
        asr = FakeAsrClient(transcript="unused")
        agent = FakeAgentClient(deltas=["hello."])
        tts = FakeTtsClient()
        ws = FakeGatewayWebSocket([connect_payload()])
        gateway = create_gateway(asr_client=asr, agent_client=agent, tts_client=tts)

        running = asyncio.create_task(gateway.handle_device_ws(ws))
        await wait_until(lambda: json_types(ws) == ["connect_ack"])

        ws.push_json(hello_payload(cold_start_warmup=True, trace_id="wake"))
        await wait_until(lambda: "audio_chunk" in json_types(ws))

        chunks = [payload for payload in ws.sent_json if payload.get("type") == "audio_chunk"]
        self.assertEqual(len(chunks), 1)
        self.assertEqual(chunks[0]["kind"], "wake_greeting")
        self.assertEqual(tts.requests[0].text, "hello.")
        self.assertEqual(asr.requests, [])
        self.assertNotIn("agent_session_key", repr(ws.sent_json))

        ws.push_json({"type": "end", "session_id": SESSION_ID, "trace_id": "bye"})
        await running
        self.assertTrue(ws.closed)

    async def test_gateway_device_session_pipeline_audio_turn(self) -> None:
        asr = FakeAsrClient(transcript="你好")
        agent = FakeAgentClient(deltas=["收到，马上来。"])
        tts = FakeTtsClient()
        ws = FakeGatewayWebSocket([connect_payload(output_sample_rate=24000)])
        gateway = create_gateway(asr_client=asr, agent_client=agent, tts_client=tts)

        running = asyncio.create_task(gateway.handle_device_ws(ws))
        await wait_until(lambda: json_types(ws) == ["connect_ack"])

        ws.push_json(hello_payload(cold_start_warmup=False, trace_id="hello"))
        await wait_until(lambda: json_types(ws) == ["connect_ack", "event", "hello_ack"])
        session_id = ws.sent_json[1]["session_id"]
        agent_session_key = derive_agent_session_key("device_aabbccddeeff", str(session_id))

        ws.push_json(audio_metadata(trace_id="turn", actual_bytes=4))
        ws.push_binary(b"\x01\x00\x02\x00")
        await wait_until(lambda: any(payload.get("event") == "turn_done" for payload in ws.sent_json))

        self.assertEqual(asr.requests[0].audio_bytes, b"\x01\x00\x02\x00")
        self.assertEqual(agent.stream_requests[0].user_text, "你好")
        self.assertEqual([request.text for request in tts.requests], ["收到", "马上来"])
        chunks = [payload for payload in ws.sent_json if payload.get("type") == "audio_chunk"]
        self.assertEqual([chunk["text"] for chunk in chunks], ["收到", "马上来"])
        self.assertEqual(chunks[0]["kind"], "reply")
        self.assertEqual(chunks[0]["session_id"], SESSION_ID)
        self.assertEqual(chunks[0]["turn_id"], TURN_ID)
        self.assertEqual(chunks[0]["audio_format"], "pcm_s16le")
        self.assertEqual(chunks[0]["sample_rate"], 24000)
        self.assertEqual(ws.sent_json[-1]["event"], "turn_done")
        self.assertEqual(ws.sent_binary and len(ws.sent_binary[0]) > 0, True)
        self.assertNotIn("agent_session_key", repr(ws.sent_json))
        self.assertNotIn(agent_session_key, repr(ws.sent_json))

        ws.push_json({"type": "end", "session_id": SESSION_ID, "trace_id": "bye"})
        await running
        self.assertTrue(ws.closed)
        self.assertEqual(gateway.sessions, {})

    async def test_control_only_short_circuits_agent_and_tts(self) -> None:
        asr = FakeAsrClient(transcript="stop")
        agent = FakeAgentClient(deltas=["unused"])
        tts = FakeTtsClient()
        ws = FakeGatewayWebSocket([connect_payload()])
        gateway = create_gateway(asr_client=asr, agent_client=agent, tts_client=tts)

        running = asyncio.create_task(gateway.handle_device_ws(ws))
        await wait_until(lambda: json_types(ws) == ["connect_ack"])
        ws.push_json(hello_payload(cold_start_warmup=False))
        await wait_until(lambda: len(ws.sent_json) >= 3)

        ws.push_json(audio_metadata())
        ws.push_binary(b"\x00\x00")
        await wait_until(lambda: any(payload.get("event") == "device_control" for payload in ws.sent_json))

        self.assertEqual(agent.stream_requests, [])
        self.assertEqual(tts.requests, [])
        self.assertEqual(ws.sent_binary, [])

        ws.push_json({"type": "end", "session_id": SESSION_ID})
        await running

    async def test_second_audio_returns_busy_while_voice_worker_running(self) -> None:
        asr = FakeAsrClient(transcript="你好")
        agent = FakeAgentClient(deltas=["收到，马上来。"])
        tts = BlockingTtsClient()
        ws = FakeGatewayWebSocket([connect_payload()])
        gateway = create_gateway(asr_client=asr, agent_client=agent, tts_client=tts)

        running = asyncio.create_task(gateway.handle_device_ws(ws))
        await wait_until(lambda: json_types(ws) == ["connect_ack"])
        ws.push_json(hello_payload(cold_start_warmup=False))
        await wait_until(lambda: len(ws.sent_json) >= 3)

        ws.push_json(audio_metadata(trace_id="first"))
        ws.push_binary(b"\x00\x00")
        await wait_until(lambda: tts.started.is_set())

        ws.push_json(audio_metadata(trace_id="second", turn_id="turn_app_2"))
        ws.push_binary(b"\x00\x00")
        await wait_until(lambda: "voice_pipeline_busy" in error_codes(ws))

        self.assertEqual(len(asr.requests), 1)
        self.assertEqual(len(agent.stream_requests), 1)

        ws.push_json({"type": "end", "session_id": SESSION_ID, "trace_id": "bye"})
        await running
        self.assertTrue(tts.cancelled)


    async def test_idle_timeout_closes_connection_and_cleans_gateway_session(self) -> None:
        asr = FakeAsrClient(transcript="unused")
        agent = FakeAgentClient(deltas=["unused"])
        tts = FakeTtsClient()
        ws = FakeGatewayWebSocket([connect_payload()])
        gateway = create_gateway(asr_client=asr, agent_client=agent, tts_client=tts, idle_timeout_s=0.01)

        await gateway.handle_device_ws(ws)

        self.assertIn("idle_timeout", disconnect_reasons(ws))
        self.assertTrue(ws.closed)
        self.assertEqual(gateway.sessions, {})

    async def test_disconnect_after_hello_cleans_gateway_session(self) -> None:
        asr = FakeAsrClient(transcript="unused")
        agent = FakeAgentClient(deltas=["unused"])
        tts = FakeTtsClient()
        ws = FakeGatewayWebSocket([connect_payload()])
        gateway = create_gateway(asr_client=asr, agent_client=agent, tts_client=tts)

        running = asyncio.create_task(gateway.handle_device_ws(ws))
        await wait_until(lambda: json_types(ws) == ["connect_ack"])
        ws.push_json(hello_payload(cold_start_warmup=False, trace_id="hello"))
        await wait_until(lambda: any(payload.get("event") == "session_started" for payload in ws.sent_json))

        await ws.close()
        await running

        self.assertTrue(ws.closed)
        self.assertEqual(gateway.sessions, {})


class FakeGatewayWebSocket:
    def __init__(self, incoming_json: list[object]) -> None:
        self.sent_json: list[dict[str, object]] = []
        self.sent_binary: list[bytes] = []
        self.closed = False
        self._json_in: asyncio.Queue[object | None] = asyncio.Queue()
        self._binary_in: asyncio.Queue[bytes | None] = asyncio.Queue()
        for payload in incoming_json:
            self.push_json(payload)

    def push_json(self, payload: object) -> None:
        self._json_in.put_nowait(payload)

    def push_binary(self, payload: bytes) -> None:
        self._binary_in.put_nowait(payload)

    async def recv_json(self, timeout_s: float | None = None) -> object:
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
        self.sent_json.append(payload)

    async def send_binary(self, payload: bytes) -> None:
        self.sent_binary.append(payload)

    async def close(self) -> None:
        if self.closed:
            return
        self.closed = True
        self._json_in.put_nowait(None)
        self._binary_in.put_nowait(None)


class FakeAsrClient:
    def __init__(self, *, transcript: str) -> None:
        self.transcript = transcript
        self.requests: list[AsrRequest] = []

    async def transcribe(self, request: AsrRequest) -> AsrResult:
        self.requests.append(request)
        return AsrResult(
            transcript=self.transcript,
            segments=[],
            confidence=1.0,
            timing=AsrTiming(started_at_ms=0, ended_at_ms=1, latency_ms=1),
            provider_info=AsrProviderInfo(provider="fake"),
        )


class FakeAgentClient:
    def __init__(self, *, deltas: list[str]) -> None:
        self.deltas = deltas
        self.stream_requests: list[AgentRequest] = []

    async def run(self, request: AgentRequest) -> AgentResult:
        raise NotImplementedError("integration tests use stream")

    async def stream(self, request: AgentRequest) -> AsyncIterator[AgentStreamEvent]:
        self.stream_requests.append(request)
        for delta in self.deltas:
            yield AgentStreamEvent(event_type="delta", delta=delta)
        yield AgentStreamEvent(event_type="done", full_text="".join(self.deltas))

    async def close(self, *, drain: bool = True, timeout_s: float = 10.0) -> None:
        return None


class FakeTtsClient:
    def __init__(self) -> None:
        self.requests: list[TtsRequest] = []

    async def synthesize(self, request: TtsRequest) -> TtsResult:
        self.requests.append(request)
        return tts_result()

    async def close(self, *, drain: bool = True, timeout_s: float = 10.0) -> None:
        return None


class BlockingTtsClient(FakeTtsClient):
    def __init__(self) -> None:
        super().__init__()
        self.started = asyncio.Event()
        self.cancelled = False

    async def synthesize(self, request: TtsRequest) -> TtsResult:
        self.requests.append(request)
        self.started.set()
        try:
            await asyncio.Event().wait()
        except asyncio.CancelledError:
            self.cancelled = True
            raise
        raise AssertionError("blocking TTS should be cancelled")


def connect_payload(*, output_sample_rate: int = 16000) -> dict[str, object]:
    return {
        "type": "connect",
        "device_id": "device_aabbccddeeff",
        "input_audio_config": {
            "format": "pcm_s16le",
            "sample_rate": 16000,
            "channels": 1,
            "bits_per_sample": 16,
        },
        "output_audio_config": {
            "format": "pcm_s16le",
            "sample_rate": output_sample_rate,
            "channels": 1,
            "bits_per_sample": 16,
        },
    }


def hello_payload(*, session_id: str = SESSION_ID, cold_start_warmup: bool = False, trace_id: str = "trace") -> dict[str, object]:
    return {
        "type": "hello",
        "session_id": session_id,
        "cold_start_warmup": cold_start_warmup,
        "trace_id": trace_id,
    }


def audio_metadata(*, trace_id: str = "trace", actual_bytes: int = 2, session_id: str = SESSION_ID, turn_id: str = TURN_ID) -> dict[str, object]:
    return {
        "type": "audio",
        "session_id": session_id,
        "turn_id": turn_id,
        "trace_id": trace_id,
        "audio_format": "pcm_s16le",
        "sample_rate": 16000,
        "channels": 1,
        "bits_per_sample": 16,
        "actual_bytes": actual_bytes,
        "duration_ms": 1,
    }


def tts_result() -> TtsResult:
    return TtsResult(
        audio=TtsAudioRef(bytes_data=make_wav_bytes(), format="wav"),
        timing=TtsTiming(started_at_ms=0, ended_at_ms=1, latency_ms=1),
        provider_info=TtsProviderInfo(provider="fake"),
    )


def make_wav_bytes() -> bytes:
    buffer = io.BytesIO()
    with wave.open(buffer, "wb") as wav:
        wav.setnchannels(1)
        wav.setsampwidth(2)
        wav.setframerate(16000)
        wav.writeframes(b"\x01\x00\x02\x00" * 40)
    return buffer.getvalue()


def json_types(ws: FakeGatewayWebSocket) -> list[object]:
    return [payload.get("type") for payload in ws.sent_json]


def error_codes(ws: FakeGatewayWebSocket) -> list[object]:
    return [payload["code"] for payload in ws.sent_json if payload.get("type") == "error"]


def disconnect_reasons(ws: FakeGatewayWebSocket) -> list[object]:
    return [payload["reason"] for payload in ws.sent_json if payload.get("type") == "disconnect"]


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
