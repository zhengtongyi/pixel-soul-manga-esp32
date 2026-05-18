from __future__ import annotations

import unittest
from pathlib import Path
from unittest.mock import patch

from cloud_new.app import DeviceAudioConfig, DeviceAudioStreamConfig, DeviceSession, Gateway
from cloud_new.app.factory import create_device_session_factory, create_gateway, create_gateway_from_config_files
from cloud_new.pipeline import VoicePipelineConfig


class AppFactoryTests(unittest.IsolatedAsyncioTestCase):
    async def test_device_session_factory_creates_session_with_independent_pipeline(self) -> None:
        asr_client = object()
        agent_client = object()
        tts_client = object()
        session_factory = create_device_session_factory(
            asr_client=asr_client,
            agent_client=agent_client,
            tts_client=tts_client,
            pipeline_config=VoicePipelineConfig(min_sentence_chars=3),
        )

        first = session_factory(
            device_id="device_aabbccddeeff",
            transport=FakeGatewayWebSocket([]),
            audio_config=DeviceAudioConfig(),
            idle_timeout_s=1.0,
        )
        second = session_factory(
            device_id="device_001122334455",
            transport=FakeGatewayWebSocket([]),
            audio_config=DeviceAudioConfig(
                input=DeviceAudioStreamConfig(format="wav"),
                output=DeviceAudioStreamConfig(sample_rate=24000, gain_db=6),
            ),
            idle_timeout_s=2.0,
        )

        self.assertIsInstance(first, DeviceSession)
        self.assertIsInstance(second, DeviceSession)
        self.assertIsNot(first._pipeline, second._pipeline)
        self.assertIs(first._pipeline._asr_client, asr_client)
        self.assertIs(second._pipeline._asr_client, asr_client)
        self.assertIs(first._pipeline._agent_client, agent_client)
        self.assertIs(first._pipeline._tts_client, tts_client)
        self.assertEqual(first.audio_config.input.format, "pcm_s16le")
        self.assertEqual(second.audio_config.input.format, "wav")
        self.assertEqual(second._pipeline._config.target_sample_rate, 24000)
        self.assertEqual(second._pipeline._config.target_gain_db, 6)

    async def test_create_gateway_handles_connect_with_factory_session(self) -> None:
        gateway = create_gateway(asr_client=object(), agent_client=object(), tts_client=object(), idle_timeout_s=0.01)
        ws = FakeGatewayWebSocket([connect_payload()])

        await gateway.handle_device_ws(ws)

        self.assertIsInstance(gateway, Gateway)
        self.assertEqual(ws.sent_json[0]["type"], "connect_ack")
        self.assertEqual(ws.sent_json[0]["device_id"], "device_aabbccddeeff")
        self.assertTrue(ws.closed)
        self.assertEqual(gateway.sessions, {})

    async def test_create_gateway_from_config_files_uses_existing_client_factories(self) -> None:
        asr_client = object()
        agent_client = object()
        tts_client = object()
        asr_path = Path("asr.json")
        agent_path = Path("agent.json")
        tts_path = Path("tts.json")

        with (
            patch("cloud_new.app.factory.create_asr_client_from_config_file", return_value=asr_client) as create_asr,
            patch("cloud_new.app.factory.create_agent_client_from_config_file", return_value=agent_client) as create_agent,
            patch("cloud_new.app.factory.create_tts_client_from_config_file", return_value=tts_client) as create_tts,
        ):
            gateway = create_gateway_from_config_files(
                asr_config_path=asr_path,
                agent_config_path=agent_path,
                tts_config_path=tts_path,
                pipeline_config=VoicePipelineConfig(max_sentence_chars=12),
                idle_timeout_s=3.0,
            )

        create_asr.assert_called_once_with(asr_path)
        create_agent.assert_called_once_with(agent_path)
        create_tts.assert_called_once_with(tts_path)
        self.assertIsInstance(gateway, Gateway)

        session = gateway._device_session_factory(
            device_id="device_aabbccddeeff",
            transport=FakeGatewayWebSocket([]),
            audio_config=DeviceAudioConfig(),
            idle_timeout_s=3.0,
        )
        self.assertIs(session._pipeline._asr_client, asr_client)
        self.assertIs(session._pipeline._agent_client, agent_client)
        self.assertIs(session._pipeline._tts_client, tts_client)


class FakeGatewayWebSocket:
    def __init__(self, incoming_json: list[object]) -> None:
        self.incoming_json = incoming_json
        self.sent_json: list[dict[str, object]] = []
        self.sent_binary: list[bytes] = []
        self.closed = False

    async def recv_json(self, timeout_s: float | None = None) -> object:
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


def connect_payload() -> dict[str, object]:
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
            "sample_rate": 16000,
            "channels": 1,
            "bits_per_sample": 16,
        },
    }


if __name__ == "__main__":
    unittest.main()
