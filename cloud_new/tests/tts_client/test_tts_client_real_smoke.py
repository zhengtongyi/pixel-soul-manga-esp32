from __future__ import annotations

import asyncio
import os
import unittest

from cloud_new.audio import normalize_tts_audio
from cloud_new.clients.tts_client import (
    TtsRequest,
    TtsRequestMetadata,
    create_tts_client_from_config_file,
    load_tts_client_config,
)


REAL_SMOKE_ENV = "PIXEL_SOUL_TTS_REAL_SMOKE"


class TtsClientRealSmokeTests(unittest.TestCase):
    def setUp(self) -> None:
        if os.environ.get(REAL_SMOKE_ENV) != "1":
            self.skipTest(f"set {REAL_SMOKE_ENV}=1 to run real TTS smoke")

    def test_real_tts_returns_audio_and_normalizes_to_device_pcm(self) -> None:
        config = load_tts_client_config()
        if config.provider.strip().lower() in {"mock", "mock_tts", "mock-tts"}:
            self.skipTest("TTS config must use a real provider")

        client = create_tts_client_from_config_file()
        try:
            result = asyncio.run(
                client.synthesize(
                    TtsRequest(
                        text="你好，我是像素魂。",
                        metadata=TtsRequestMetadata(
                            session_id="tts-smoke-session",
                            turn_id="tts-smoke-turn",
                            device_id="tts-smoke-device",
                            text_len=8,
                        ),
                        trace_id="tts-real-smoke",
                    )
                )
            )
        finally:
            close_result = client.close()
            if hasattr(close_result, "__await__"):
                asyncio.run(close_result)

        self.assertEqual(result.provider_info.provider, config.provider)
        normalized = normalize_tts_audio(result.audio)
        self.assertGreater(len(normalized.bytes_data), 0)
        self.assertEqual(normalized.format, "pcm_s16le")
        self.assertEqual(normalized.sample_rate, 16000)
        self.assertEqual(normalized.channels, 1)


if __name__ == "__main__":
    unittest.main()
