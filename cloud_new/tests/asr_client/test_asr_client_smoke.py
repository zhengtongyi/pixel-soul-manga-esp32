from __future__ import annotations

import asyncio
import hashlib
import os
import unittest
import wave
from pathlib import Path

from cloud_new.clients.asr_client import (
    AsrAudioMetadata,
    AsrError,
    AsrRequest,
    Qwen3LocalAsrClient,
    Qwen3LocalAsrConfig,
)
from cloud_new.clients.asr_client.config import load_asr_client_config

from cloud_new.tests.asr_client.asr_test_recorder import AsrTestRecorder, now_ms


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


def _metadata_for_audio(path: Path) -> AsrAudioMetadata:
    if path.suffix.lower() == ".pcm":
        sample_rate = int(os.environ.get("PIXEL_SOUL_ASR_SMOKE_PCM_SAMPLE_RATE", "24000"))
        channels = int(os.environ.get("PIXEL_SOUL_ASR_SMOKE_PCM_CHANNELS", "1"))
        bits_per_sample = int(os.environ.get("PIXEL_SOUL_ASR_SMOKE_PCM_BITS", "16"))
        duration_ms = int(path.stat().st_size * 8 * 1000 / sample_rate / channels / bits_per_sample)
        return AsrAudioMetadata(
            audio_format="pcm_s16le",
            sample_rate=sample_rate,
            channels=channels,
            bits_per_sample=bits_per_sample,
            duration_ms=duration_ms,
            bytes_len=path.stat().st_size,
        )
    return _metadata_for_wav(path)


def _real_smoke_enabled() -> bool:
    return os.environ.get("PIXEL_SOUL_ASR_REAL_SMOKE") == "1"


def _path_record(path: Path) -> dict[str, str]:
    return {
        "basename": path.name,
        "sha256_12": hashlib.sha256(str(path).encode("utf-8")).hexdigest()[:12],
    }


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

    async def test_smoke_qwen3_local_real_model(self) -> None:
        case_id = "smoke_qwen3_local_real"
        type(self).total += 1
        if not _real_smoke_enabled():
            type(self).skipped += 1
            self.recorder.event(case_id, "case_skipped", reason="PIXEL_SOUL_ASR_REAL_SMOKE is not 1")
            self.skipTest("set PIXEL_SOUL_ASR_REAL_SMOKE=1 to run local model smoke")

        started_at_ms = now_ms()
        self.recorder.event(case_id, "case_started")
        config = load_asr_client_config()
        if config.provider.strip().lower() != "qwen3_local":
            type(self).skipped += 1
            self.recorder.event(case_id, "case_skipped", reason="ASR config provider is not qwen3_local")
            self.skipTest("ASR config provider must be qwen3_local for real local smoke")
        if not config.model_path:
            type(self).failed += 1
            self.fail("ASR config qwen3_local.model_path is required")
        smoke_wav = os.environ.get("PIXEL_SOUL_ASR_SMOKE_WAV")
        if not smoke_wav:
            type(self).failed += 1
            self.fail("PIXEL_SOUL_ASR_SMOKE_WAV is required for real local smoke")

        model_path = Path(config.model_path)
        audio_path = Path(smoke_wav)
        if not model_path.exists():
            type(self).failed += 1
            self.fail(f"model path not found: {model_path}")
        if not audio_path.exists():
            type(self).failed += 1
            self.fail(f"smoke audio not found: {audio_path}")

        metadata = _metadata_for_audio(audio_path)
        request = AsrRequest(metadata=metadata, audio_path=str(audio_path), trace_id="smoke_qwen3_local_real_001")
        client_create_started_at_ms = now_ms()
        client = Qwen3LocalAsrClient(
            Qwen3LocalAsrConfig(
                model_path=str(model_path),
                device_map=config.device_map or "cuda:0",
                dtype=config.dtype or "bfloat16",
                language=config.language,
                max_new_tokens=config.max_new_tokens or 256,
                max_queue_size=config.max_queue_size or 1,
            )
        )
        client_create_ms = now_ms() - client_create_started_at_ms

        try:
            self.recorder.event(case_id, "asr_request_enqueued", provider="qwen3_local", trace_id=request.trace_id)
            self.recorder.event(case_id, "asr_job_started", provider="qwen3_local", trace_id=request.trace_id)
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
                "model_path": _path_record(model_path),
                "trace_id": request.trace_id,
                "input_path": _path_record(audio_path),
                "transcript": result.transcript,
                "is_empty_transcript": result.transcript == "",
                "client_create_ms": client_create_ms,
                "latency_ms": result.timing.latency_ms,
                "queue_wait_ms": raw.get("queue_wait_ms"),
                "model_load_ms": raw.get("model_load_ms"),
                "audio_prepare_ms": raw.get("audio_prepare_ms"),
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
                "model_load_ms": raw.get("model_load_ms"),
                "audio_prepare_ms": raw.get("audio_prepare_ms"),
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
                "client_create_ms": client_create_ms,
                "input": {
                    "audio_source": "audio_path",
                    "audio_path": _path_record(audio_path),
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
