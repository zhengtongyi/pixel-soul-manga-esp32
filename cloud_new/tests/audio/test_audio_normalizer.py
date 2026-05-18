from __future__ import annotations

import io
import shutil
import tempfile
import unittest
import wave
from pathlib import Path

from cloud_new.audio import normalize_tts_audio
from cloud_new.clients.tts_client import (
    TTS_INVALID_CONFIG,
    TTS_OUTPUT_EMPTY,
    TtsAudioRef,
    TtsInputError,
    TtsProviderError,
)


class AudioNormalizerTests(unittest.TestCase):
    def test_normalize_wav_resamples_stereo_to_pcm_s16le_mono(self) -> None:
        wav_bytes = make_wav_bytes(sample_rate=24000, channels=2, sample_width=2, frames=240)

        result = normalize_tts_audio(TtsAudioRef(bytes_data=wav_bytes, format="wav"))

        self.assertEqual(result.format, "pcm_s16le")
        self.assertEqual(result.sample_rate, 16000)
        self.assertEqual(result.channels, 1)
        self.assertEqual(result.bit_depth, 16)
        self.assertEqual(result.source_format, "wav")
        self.assertEqual(result.source_sample_rate, 24000)
        self.assertEqual(result.source_channels, 2)
        self.assertEqual(result.source_bit_depth, 16)
        self.assertGreater(len(result.bytes_data), 0)
        self.assertEqual(len(result.bytes_data) % 2, 0)
        self.assertIsNotNone(result.duration_ms)

    def test_normalize_pcm_s16le_keeps_format_and_duration(self) -> None:
        pcm = b"\x01\x00\x02\x00" * 160

        result = normalize_tts_audio(
            TtsAudioRef(bytes_data=pcm, format="pcm_s16le", sample_rate=16000, channels=1)
        )

        self.assertEqual(result.bytes_data, pcm)
        self.assertEqual(result.format, "pcm_s16le")
        self.assertEqual(result.sample_rate, 16000)
        self.assertEqual(result.channels, 1)
        self.assertEqual(result.bit_depth, 16)
        self.assertEqual(result.duration_ms, 20)

    def test_normalize_wav_path_detects_format_from_suffix(self) -> None:
        wav_bytes = make_wav_bytes(sample_rate=16000, channels=1, sample_width=2, frames=80)
        with tempfile.TemporaryDirectory() as temp_dir:
            path = Path(temp_dir) / "tts-output.wav"
            path.write_bytes(wav_bytes)

            result = normalize_tts_audio(TtsAudioRef(path=str(path)))

        self.assertEqual(result.source_format, "wav")
        self.assertEqual(result.sample_rate, 16000)
        self.assertGreater(len(result.bytes_data), 0)

    @unittest.skipUnless(shutil.which("ffmpeg"), "ffmpeg is required for gain_db conversion")
    def test_gain_db_uses_ffmpeg_volume_before_pcm_output(self) -> None:
        wav_bytes = make_wav_from_samples(sample_rate=16000, samples=[1000] * 80)

        result = normalize_tts_audio(TtsAudioRef(bytes_data=wav_bytes, format="wav"), gain_db=6)

        samples = pcm_s16le_samples(result.bytes_data)
        self.assertEqual(result.gain_db, 6)
        self.assertGreater(max(samples), 1800)
        self.assertLess(max(samples), 2500)

    def test_rejects_empty_audio(self) -> None:
        with self.assertRaises(TtsProviderError) as ctx:
            normalize_tts_audio(TtsAudioRef(bytes_data=b"", format="pcm_s16le"))

        self.assertEqual(ctx.exception.code, TTS_OUTPUT_EMPTY)

    def test_rejects_unsupported_source_format(self) -> None:
        with self.assertRaises(TtsInputError) as ctx:
            normalize_tts_audio(TtsAudioRef(bytes_data=b"not-mp3", format="mp3"))

        self.assertEqual(ctx.exception.code, TTS_INVALID_CONFIG)

    def test_rejects_odd_pcm_byte_length(self) -> None:
        with self.assertRaises(TtsInputError) as ctx:
            normalize_tts_audio(TtsAudioRef(bytes_data=b"\x01", format="pcm_s16le"))

        self.assertEqual(ctx.exception.code, TTS_INVALID_CONFIG)

    def test_rejects_unsupported_target_config(self) -> None:
        cases = [
            {"target_format": "wav"},
            {"target_sample_rate": 0},
            {"target_channels": 2},
            {"gain_db": 25},
            {"gain_db": True},
        ]

        for kwargs in cases:
            with self.subTest(kwargs=kwargs):
                with self.assertRaises(TtsInputError) as ctx:
                    normalize_tts_audio(TtsAudioRef(bytes_data=b"\x00\x00", format="pcm_s16le"), **kwargs)
                self.assertEqual(ctx.exception.code, TTS_INVALID_CONFIG)


def make_wav_bytes(*, sample_rate: int, channels: int, sample_width: int, frames: int) -> bytes:
    """构造很短的 WAV，避免测试依赖外部音频文件。"""

    frame = bytes([0x10] * sample_width * channels)
    buffer = io.BytesIO()
    with wave.open(buffer, "wb") as wav:
        wav.setnchannels(channels)
        wav.setsampwidth(sample_width)
        wav.setframerate(sample_rate)
        wav.writeframes(frame * frames)
    return buffer.getvalue()


def make_wav_from_samples(*, sample_rate: int, samples: list[int]) -> bytes:
    pcm = b"".join(int(sample).to_bytes(2, "little", signed=True) for sample in samples)
    buffer = io.BytesIO()
    with wave.open(buffer, "wb") as wav:
        wav.setnchannels(1)
        wav.setsampwidth(2)
        wav.setframerate(sample_rate)
        wav.writeframes(pcm)
    return buffer.getvalue()


def pcm_s16le_samples(pcm: bytes) -> list[int]:
    return [int.from_bytes(pcm[i : i + 2], "little", signed=True) for i in range(0, len(pcm), 2)]


if __name__ == "__main__":
    unittest.main()
