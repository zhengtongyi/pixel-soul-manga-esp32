from __future__ import annotations

import asyncio
import os
import unittest
import wave
from pathlib import Path

from cloud_new.clients.asr_client import (
    AsrAudioMetadata,
    AsrClientConfig,
    AsrError,
    AsrRequest,
    Qwen3LocalAsrClient,
    Qwen3LocalAsrConfig,
    create_asr_client,
)

from .asr_test_recorder import AsrTestRecorder, now_ms


DEFAULT_MODEL_PATH = Path("D:/Tools/ESP-IDF/projects/LLM_Agent/models/Qwen3-ASR-06B")
DEFAULT_INPUT_WAV = Path(
    "D:/Tools/ESP-IDF/projects/LLM_Agent/debug_wavs/stream_20260420_204145_round04_end_stream_raw.wav"
)


def _pcm_silence_100ms() -> bytes:
    return b"\x00\x00" * 1600


def _metadata_for_pcm(pcm: bytes) -> AsrAudioMetadata:
    return AsrAudioMetadata(
        audio_format="pcm_s16le",
        sample_rate=16000,
        channels=1,
        bits_per_sample=16,
        duration_ms=100,
        bytes_len=len(pcm),
    )


def _metadata_for_wav(path: Path) -> AsrAudioMetadata:
    with wave.open(str(path), "rb") as wav:
        frames = wav.getnframes()
        sample_rate = wav.getframerate()
        duration_ms = int(frames * 1000 / sample_rate) if sample_rate else None
        return AsrAudioMetadata(
            audio_format="wav",
            sample_rate=sample_rate,
            channels=wav.getnchannels(),
            bits_per_sample=wav.getsampwidth() * 8,
            duration_ms=duration_ms,
            bytes_len=path.stat().st_size,
        )


def _real_smoke_enabled() -> bool:
    return os.environ.get("PIXEL_SOUL_ASR_REAL_SMOKE") == "1"


class AsrClientSmokeTests(unittest.IsolatedAsyncioTestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.recorder = AsrTestRecorder()
        cls.total = 0
        cls.passed = 0
        cls.failed = 0
        cls.skipped = 0

    @classmethod
    def tearDownClass(cls) -> None:
        cls.recorder.finalize(
            total=cls.total,
            passed=cls.passed,
            failed=cls.failed,
            skipped=cls.skipped,
            real_provider_enabled=_real_smoke_enabled(),
        )

    async def test_smoke_mock(self) -> None:
        case_id = "smoke_mock"
        type(self).total += 1
        started_at_ms = now_ms()
        self.recorder.event(case_id, "case_started")
        pcm = _pcm_silence_100ms()
        artifact = self.recorder.write_artifact_bytes("sample_100ms_silence.pcm", pcm)

        client = create_asr_client(AsrClientConfig(provider="mock", mock_transcript="你好"))
        request = AsrRequest(metadata=_metadata_for_pcm(pcm), audio_bytes=pcm, trace_id="smoke_mock_001")
        result = await client.transcribe(request)

        self.assertEqual(result.transcript, "你好")
        self.assertEqual(result.provider_info.provider, "mock")
        self.assertGreaterEqual(result.timing.latency_ms, 0)
        ended_at_ms = now_ms()
        type(self).passed += 1
        self.recorder.record_mock_call(
            {
                "case_id": case_id,
                "provider": "mock",
                "trace_id": request.trace_id,
                "input_bytes_len": len(pcm),
                "input_artifact": artifact,
                "metadata": request.metadata.__dict__,
                "returned_transcript": result.transcript,
                "latency_ms": result.timing.latency_ms,
            }
        )
        self.recorder.record_timing(
            {
                "case_id": case_id,
                "provider": "mock",
                "latency_ms": result.timing.latency_ms,
                "queue_wait_ms": None,
                "infer_latency_ms": None,
            }
        )
        self.recorder.write_case(
            case_id,
            {
                "case_id": case_id,
                "suite": "clients/asr_client",
                "result": "passed",
                "started_at_ms": started_at_ms,
                "ended_at_ms": ended_at_ms,
                "duration_ms": ended_at_ms - started_at_ms,
                "provider": "mock",
                "mode": "mock",
                "input": {
                    "audio_source": "audio_bytes",
                    "audio_artifact": artifact,
                    **request.metadata.__dict__,
                },
                "assertions": [
                    {"name": "transcript_matches", "result": "passed"},
                    {"name": "provider_is_mock", "result": "passed"},
                    {"name": "latency_recorded", "result": "passed"},
                ],
                "asr_results": [_asr_result_record(request.trace_id, result)],
                "errors": [],
            },
        )
        self.recorder.event(case_id, "case_finished", result="passed")

    async def test_smoke_qwen3_local_real_model(self) -> None:
        case_id = "smoke_qwen3_local_real"
        type(self).total += 1
        if not _real_smoke_enabled():
            type(self).skipped += 1
            self.recorder.event(case_id, "case_skipped", reason="PIXEL_SOUL_ASR_REAL_SMOKE is not 1")
            self.skipTest("set PIXEL_SOUL_ASR_REAL_SMOKE=1 to run local model smoke")

        started_at_ms = now_ms()
        self.recorder.event(case_id, "case_started")
        model_path = Path(os.environ.get("PIXEL_SOUL_QWEN3_ASR_MODEL_PATH", str(DEFAULT_MODEL_PATH)))
        audio_path = Path(os.environ.get("PIXEL_SOUL_ASR_SMOKE_WAV", str(DEFAULT_INPUT_WAV)))
        if not model_path.exists():
            type(self).failed += 1
            self.fail(f"model path not found: {model_path}")
        if not audio_path.exists():
            type(self).failed += 1
            self.fail(f"smoke audio not found: {audio_path}")

        metadata = _metadata_for_wav(audio_path)
        request = AsrRequest(metadata=metadata, audio_path=str(audio_path), trace_id="smoke_qwen3_local_real_001")
        client = Qwen3LocalAsrClient(
            Qwen3LocalAsrConfig(
                model_path=str(model_path),
                device_map=os.environ.get("PIXEL_SOUL_QWEN3_ASR_DEVICE_MAP", "cuda:0"),
                dtype=os.environ.get("PIXEL_SOUL_QWEN3_ASR_DTYPE", "bfloat16"),
                language=os.environ.get("PIXEL_SOUL_QWEN3_ASR_LANGUAGE") or None,
                max_new_tokens=int(os.environ.get("PIXEL_SOUL_QWEN3_ASR_MAX_NEW_TOKENS", "256")),
                max_queue_size=1,
            )
        )

        try:
            self.recorder.event(case_id, "asr_request_enqueued", provider="qwen3_local", trace_id=request.trace_id)
            result = await asyncio.wait_for(client.transcribe(request), timeout=300)
            self.assertIsInstance(result.transcript, str)
            self.assertEqual(result.provider_info.provider, "qwen3_local")
            self.assertGreaterEqual(result.timing.latency_ms, 0)
            raw = result.provider_info.raw or {}
            self.assertIn("queue_wait_ms", raw)
            self.assertIn("infer_latency_ms", raw)
        except AsrError as exc:
            type(self).failed += 1
            self.recorder.event(case_id, "asr_error", code=exc.code, provider=exc.provider, message=exc.message)
            raise
        finally:
            await client.close(drain=True, timeout_s=30)
            self.recorder.event(case_id, "asr_worker_stopped", provider="qwen3_local")

        ended_at_ms = now_ms()
        type(self).passed += 1
        raw = result.provider_info.raw or {}
        self.recorder.record_real_call(
            {
                "case_id": case_id,
                "provider": "qwen3_local",
                "model_path": str(model_path),
                "trace_id": request.trace_id,
                "input_path": str(audio_path),
                "transcript": result.transcript,
                "is_empty_transcript": result.transcript == "",
                "latency_ms": result.timing.latency_ms,
                "queue_wait_ms": raw.get("queue_wait_ms"),
                "infer_latency_ms": raw.get("infer_latency_ms"),
                "error": None,
            }
        )
        self.recorder.record_timing(
            {
                "case_id": case_id,
                "provider": "qwen3_local",
                "latency_ms": result.timing.latency_ms,
                "queue_wait_ms": raw.get("queue_wait_ms"),
                "infer_latency_ms": raw.get("infer_latency_ms"),
            }
        )
        self.recorder.write_case(
            case_id,
            {
                "case_id": case_id,
                "suite": "clients/asr_client",
                "result": "passed",
                "started_at_ms": started_at_ms,
                "ended_at_ms": ended_at_ms,
                "duration_ms": ended_at_ms - started_at_ms,
                "provider": "qwen3_local",
                "mode": "real_model",
                "input": {
                    "audio_source": "audio_path",
                    "audio_path": str(audio_path),
                    **metadata.__dict__,
                },
                "assertions": [
                    {"name": "transcript_is_string", "result": "passed"},
                    {"name": "provider_is_qwen3_local", "result": "passed"},
                    {"name": "queue_wait_ms_recorded", "result": "passed"},
                    {"name": "infer_latency_ms_recorded", "result": "passed"},
                ],
                "asr_results": [_asr_result_record(request.trace_id, result)],
                "errors": [],
            },
        )
        self.recorder.event(
            case_id,
            "asr_job_finished",
            provider="qwen3_local",
            trace_id=request.trace_id,
            transcript=result.transcript,
            queue_wait_ms=raw.get("queue_wait_ms"),
            infer_latency_ms=raw.get("infer_latency_ms"),
        )
        self.recorder.event(case_id, "case_finished", result="passed")


def _asr_result_record(trace_id: str | None, result: object) -> dict[str, object]:
    asr_result = result
    provider_info = asr_result.provider_info
    return {
        "trace_id": trace_id,
        "transcript": asr_result.transcript,
        "is_empty_transcript": asr_result.transcript == "",
        "timing": {
            "latency_ms": asr_result.timing.latency_ms,
            "provider_latency_ms": asr_result.timing.provider_latency_ms,
        },
        "provider_info": {
            "provider": provider_info.provider,
            "model": provider_info.model,
            "request_id": provider_info.request_id,
            "raw": provider_info.raw,
        },
    }
