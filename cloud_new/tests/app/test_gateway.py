from __future__ import annotations

import asyncio
import unittest
from collections.abc import Callable

from cloud_new.app import DeviceAudioConfig, Gateway


class GatewayAppTests(unittest.IsolatedAsyncioTestCase):
    async def test_valid_connect_creates_session_and_cleans_up_after_run(self) -> None:
        factory = FakeSessionFactory()
        ws = FakeGatewayWebSocket([connect_payload()])
        gateway = Gateway(device_session_factory=factory)

        await gateway.handle_device_ws(ws)

        self.assertEqual(factory.created_device_ids, ["device_aabbccddeeff"])
        self.assertEqual(factory.sessions[0].run_payloads, [connect_payload()])
        self.assertEqual(factory.sessions[0].audio_config, DeviceAudioConfig())
        self.assertEqual(gateway.sessions, {})
        self.assertFalse(ws.closed)

    async def test_valid_connect_accepts_24000hz_audio(self) -> None:
        factory = FakeSessionFactory()
        payload = connect_payload()
        payload["input_audio_config"] = {**input_audio_config(), "sample_rate": 24000}
        payload["output_audio_config"] = {**output_audio_config(), "gain_db": 6}
        ws = FakeGatewayWebSocket([payload])
        gateway = Gateway(device_session_factory=factory)

        await gateway.handle_device_ws(ws)

        self.assertEqual(factory.sessions[0].audio_config.input.sample_rate, 24000)
        self.assertEqual(factory.sessions[0].audio_config.output.gain_db, 6)
        self.assertEqual(ws.sent_json, [])
        self.assertFalse(ws.closed)

    async def test_invalid_first_message_sends_error_and_closes(self) -> None:
        cases = [
            "not-dict",
            {"type": "hello", "device_id": "device_aabbccddeeff"},
            {"type": "connect", "device_id": ""},
            {"type": "connect", "device_id": "dev", **split_audio_config()},
            {"type": "connect", "device_id": "device_AABBCCDDEEFF", **split_audio_config()},
            {"type": "connect", "device_id": "device_aabbccddeezz", **split_audio_config()},
            {"type": "connect", "device_id": "device_aabbccddeeff"},
            {"type": "connect", "device_id": "device_aabbccddeeff", "audio_config": input_audio_config()},
            {"type": "connect", "device_id": "device_aabbccddeeff", "input_audio_config": {"format": "mp3"}, "output_audio_config": output_audio_config()},
            {"type": "connect", "device_id": "device_aabbccddeeff", "input_audio_config": input_audio_config(), "output_audio_config": {**output_audio_config(), "format": "wav"}},
            {"type": "connect", "device_id": "device_aabbccddeeff", "input_audio_config": {**input_audio_config(), "sample_rate": True}, "output_audio_config": output_audio_config()},
            {"type": "connect", "device_id": "device_aabbccddeeff", "input_audio_config": {**input_audio_config(), "sample_rate": 44100}, "output_audio_config": output_audio_config()},
            {"type": "connect", "device_id": "device_aabbccddeeff", "input_audio_config": {**input_audio_config(), "channels": 0}, "output_audio_config": output_audio_config()},
            {"type": "connect", "device_id": "device_aabbccddeeff", "input_audio_config": {**input_audio_config(), "channels": 2}, "output_audio_config": output_audio_config()},
            {"type": "connect", "device_id": "device_aabbccddeeff", "input_audio_config": {**input_audio_config(), "bits_per_sample": 24}, "output_audio_config": output_audio_config()},
            {"type": "connect", "device_id": "device_aabbccddeeff", "input_audio_config": input_audio_config(), "output_audio_config": {**output_audio_config(), "gain_db": 25}},
            {"type": "connect", "device_id": "device_aabbccddeeff", "input_audio_config": input_audio_config(), "output_audio_config": {**output_audio_config(), "gain_db": True}},
        ]

        for first_message in cases:
            with self.subTest(first_message=first_message):
                factory = FakeSessionFactory()
                ws = FakeGatewayWebSocket([first_message])
                gateway = Gateway(device_session_factory=factory)

                await gateway.handle_device_ws(ws)

                self.assertEqual(factory.sessions, [])
                self.assertEqual(ws.sent_json[0]["type"], "error")
                self.assertEqual(ws.sent_json[0]["code"], "invalid_connect")
                self.assertTrue(ws.closed)

    async def test_replaces_existing_session_for_same_device(self) -> None:
        factory = FakeSessionFactory(block_runs=True)
        gateway = Gateway(device_session_factory=factory)
        first_ws = FakeGatewayWebSocket([connect_payload()])
        second_ws = FakeGatewayWebSocket([connect_payload()])

        first_task = asyncio.create_task(gateway.handle_device_ws(first_ws))
        await wait_until(lambda: len(factory.sessions) == 1 and "device_aabbccddeeff" in gateway.sessions)
        old_session = factory.sessions[0]

        second_task = asyncio.create_task(gateway.handle_device_ws(second_ws))
        await wait_until(lambda: old_session.closed and len(factory.sessions) == 2)
        new_session = factory.sessions[1]

        self.assertEqual(old_session.close_reason, "session_replaced")
        self.assertIs(gateway.sessions["device_aabbccddeeff"], new_session)
        new_session.finish()
        await second_task
        self.assertEqual(gateway.sessions, {})

        # 旧连接延迟结束时，不得误删已经替换过的新 session。
        gateway.sessions["device_aabbccddeeff"] = new_session
        old_session.finish()
        await first_task
        self.assertIs(gateway.sessions["device_aabbccddeeff"], new_session)

    async def test_old_session_finish_does_not_remove_new_session(self) -> None:
        factory = FakeSessionFactory(block_runs=True)
        gateway = Gateway(device_session_factory=factory)
        old_ws = FakeGatewayWebSocket([connect_payload()])

        old_task = asyncio.create_task(gateway.handle_device_ws(old_ws))
        await wait_until(lambda: len(factory.sessions) == 1)
        old_session = factory.sessions[0]

        new_session = FakeSession(device_id="device_aabbccddeeff", transport=FakeGatewayWebSocket([]), audio_config=DeviceAudioConfig())
        gateway.sessions["device_aabbccddeeff"] = new_session
        old_session.finish()
        await old_task

        self.assertIs(gateway.sessions["device_aabbccddeeff"], new_session)

    async def test_gateway_only_passes_connect_to_session(self) -> None:
        factory = FakeSessionFactory()
        connect = connect_payload(trace_id="first")
        ws = FakeGatewayWebSocket([connect, {"type": "hello"}])
        gateway = Gateway(device_session_factory=factory)

        await gateway.handle_device_ws(ws)

        self.assertEqual(ws.recv_json_calls, 1)
        self.assertEqual(factory.sessions[0].run_payloads, [connect])

    async def test_session_create_failure_sends_error_and_closes(self) -> None:
        ws = FakeGatewayWebSocket([connect_payload()])
        gateway = Gateway(device_session_factory=FailingSessionFactory())

        await gateway.handle_device_ws(ws)

        self.assertEqual(ws.sent_json[0]["code"], "session_create_failed")
        self.assertTrue(ws.closed)

    async def test_session_create_failure_keeps_old_session(self) -> None:
        old_session = FakeSession(device_id="device_aabbccddeeff", transport=FakeGatewayWebSocket([]), audio_config=DeviceAudioConfig())
        ws = FakeGatewayWebSocket([connect_payload()])
        gateway = Gateway(device_session_factory=FailingSessionFactory())
        gateway.sessions["device_aabbccddeeff"] = old_session

        await gateway.handle_device_ws(ws)

        self.assertFalse(old_session.closed)
        self.assertIs(gateway.sessions["device_aabbccddeeff"], old_session)
        self.assertEqual(ws.sent_json[0]["code"], "session_create_failed")

    async def test_new_session_is_created_before_old_session_closed(self) -> None:
        old_session = FakeSession(device_id="device_aabbccddeeff", transport=FakeGatewayWebSocket([]), audio_config=DeviceAudioConfig())
        factory = FakeSessionFactory(on_create=lambda: self.assertFalse(old_session.closed))
        ws = FakeGatewayWebSocket([connect_payload()])
        gateway = Gateway(device_session_factory=factory)
        gateway.sessions["device_aabbccddeeff"] = old_session

        await gateway.handle_device_ws(ws)

        self.assertTrue(old_session.closed)
        self.assertEqual(factory.created_device_ids, ["device_aabbccddeeff"])


class FakeGatewayWebSocket:
    def __init__(self, incoming_json: list[object]) -> None:
        self.incoming_json = incoming_json
        self.sent_json: list[dict[str, object]] = []
        self.sent_binary: list[bytes] = []
        self.closed = False
        self.recv_json_calls = 0

    async def recv_json(self, timeout_s: float | None = None) -> object:
        self.recv_json_calls += 1
        if not self.incoming_json:
            raise EOFError("no more json")
        return self.incoming_json.pop(0)

    async def recv_binary(self) -> bytes:
        return b""

    async def send_json(self, payload: dict[str, object]) -> None:
        self.sent_json.append(payload)

    async def send_binary(self, payload: bytes) -> None:
        self.sent_binary.append(payload)

    async def close(self) -> None:
        self.closed = True


class FakeSessionFactory:
    def __init__(self, *, block_runs: bool = False, on_create: Callable[[], None] | None = None) -> None:
        self.block_runs = block_runs
        self.on_create = on_create
        self.sessions: list[FakeSession] = []

    @property
    def created_device_ids(self) -> list[str]:
        return [session.device_id for session in self.sessions]

    def __call__(
        self,
        *,
        device_id: str,
        transport: FakeGatewayWebSocket,
        audio_config: DeviceAudioConfig,
        idle_timeout_s: float | None,
    ) -> "FakeSession":
        if self.on_create is not None:
            self.on_create()
        session = FakeSession(
            device_id=device_id,
            transport=transport,
            audio_config=audio_config,
            block_run=self.block_runs,
            idle_timeout_s=idle_timeout_s,
        )
        self.sessions.append(session)
        return session


class FailingSessionFactory:
    def __call__(
        self,
        *,
        device_id: str,
        transport: FakeGatewayWebSocket,
        audio_config: DeviceAudioConfig,
        idle_timeout_s: float | None,
    ) -> "FakeSession":
        raise RuntimeError("factory failed")


class FakeSession:
    def __init__(
        self,
        *,
        device_id: str,
        transport: FakeGatewayWebSocket,
        audio_config: DeviceAudioConfig,
        block_run: bool = False,
        idle_timeout_s: float | None = None,
    ) -> None:
        self.device_id = device_id
        self.transport = transport
        self.audio_config = audio_config
        self.idle_timeout_s = idle_timeout_s
        self.closed = False
        self.close_reason: str | None = None
        self.run_payloads: list[dict[str, object]] = []
        self._release = asyncio.Event()
        self._block_run = block_run

    async def run(self, connect_payload: dict[str, object]) -> None:
        self.run_payloads.append(connect_payload)
        if self._block_run:
            await self._release.wait()

    async def close(self, *, reason: str | None = None) -> None:
        self.close_reason = reason
        self.closed = True

    def finish(self) -> None:
        self._release.set()


def connect_payload(*, trace_id: str = "trace") -> dict[str, object]:
    return {
        "type": "connect",
        "device_id": "device_aabbccddeeff",
        "trace_id": trace_id,
        **split_audio_config(),
    }


def split_audio_config() -> dict[str, object]:
    return {
        "input_audio_config": input_audio_config(),
        "output_audio_config": output_audio_config(),
    }


def input_audio_config() -> dict[str, object]:
    return {
        "format": "pcm_s16le",
        "sample_rate": 16000,
        "channels": 1,
        "bits_per_sample": 16,
    }


def output_audio_config() -> dict[str, object]:
    return {
        "format": "pcm_s16le",
        "sample_rate": 16000,
        "channels": 1,
        "bits_per_sample": 16,
    }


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
