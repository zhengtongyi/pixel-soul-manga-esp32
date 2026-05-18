from __future__ import annotations

import asyncio
import tempfile
import threading
import time
import unittest
from pathlib import Path
from typing import Any

from cloud_new.clients.asr_client import (
    ASR_CLIENT_CLOSED,
    ASR_INPUT_EMPTY,
    ASR_INVALID_CONFIG,
    ASR_PROVIDER_BUSY,
    ASR_UNSUPPORTED_PROVIDER,
    AsrAudioMetadata,
    AsrClientConfig,
    AsrInputError,
    AsrProviderError,
    AsrRequest,
    Qwen3LocalAsrClient,
    Qwen3LocalAsrConfig,
    create_asr_client,
)
from cloud_new.clients.asr_client.config import load_asr_client_config
from cloud_new.tests.asr_client.asr_test_recorder import AsrTestRecorder, now_ms


def _pcm_bytes(ms: int = 100) -> bytes:
    samples = int(16000 * ms / 1000)
    return b"\x00\x00" * samples


def _metadata(
    *,
    audio_format: str = "pcm_s16le",
    sample_rate: int = 16000,
    channels: int = 1,
    bits_per_sample: int = 16,
    bytes_len: int | None = None,
) -> AsrAudioMetadata:
    pcm_len = len(_pcm_bytes()) if bytes_len is None else bytes_len
    return AsrAudioMetadata(
        audio_format=audio_format,
        sample_rate=sample_rate,
        channels=channels,
        bits_per_sample=bits_per_sample,
        duration_ms=100,
        bytes_len=pcm_len,
    )


def _request(trace_id: str, pcm: bytes | None = None) -> AsrRequest:
    payload = pcm or _pcm_bytes()
    return AsrRequest(metadata=_metadata(bytes_len=len(payload)), audio_bytes=payload, trace_id=trace_id)


class SequenceLocalTestModel:
    def __init__(self, *, sleep_s: float = 0.0) -> None:
        self.sleep_s = sleep_s
        self.active_count = 0
        self.max_active_count = 0
        self.calls = 0
        self.sample_rates: list[int] = []
        self._lock = threading.Lock()

    def transcribe(self, *, audio: Any, language: str | None) -> list[dict[str, str]]:
        with self._lock:
            self.active_count += 1
            self.max_active_count = max(self.max_active_count, self.active_count)
            self.calls += 1
            call_no = self.calls
            self.sample_rates.append(audio[1])
        try:
            if self.sleep_s:
                time.sleep(self.sleep_s)
            return [{"text": f"local test text {call_no}"}]
        finally:
            with self._lock:
                self.active_count -= 1


class BlockingLocalTestModel:
    def __init__(self) -> None:
        self.started = threading.Event()
        self.release = threading.Event()
        self.calls = 0
        self._lock = threading.Lock()

    def transcribe(self, *, audio: Any, language: str | None) -> list[dict[str, str]]:
        with self._lock:
            self.calls += 1
            call_no = self.calls
        self.started.set()
        self.release.wait(timeout=5)
        return [{"text": f"blocked local test text {call_no}"}]


class AsrClientCoreTests(unittest.IsolatedAsyncioTestCase):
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
            real_provider_enabled=False,
            providers_tested=["qwen3_local_test_model"],
        )

    async def test_asr_request_validation(self) -> None:
        case_id = "test_asr_request_validation"
        type(self).total += 1
        started_at_ms = now_ms()
        self.recorder.event(case_id, "case_started")
        pcm = _pcm_bytes()
        metadata = _metadata(bytes_len=len(pcm))
        client = _client_with_model(SequenceLocalTestModel())

        try:
            with self.assertRaises(AsrInputError) as empty_ctx:
                await client.transcribe(AsrRequest(metadata=metadata))
            self.assertEqual(empty_ctx.exception.code, ASR_INPUT_EMPTY)

            with tempfile.NamedTemporaryFile(suffix=".pcm", delete=False) as file_obj:
                file_obj.write(pcm)
                path = Path(file_obj.name)
            self.addAsyncCleanup(_unlink_path, path)

            with self.assertRaises(AsrInputError) as both_ctx:
                await client.transcribe(AsrRequest(metadata=metadata, audio_path=str(path), audio_bytes=pcm))
            self.assertEqual(both_ctx.exception.code, ASR_INPUT_EMPTY)

            bytes_result = await client.transcribe(AsrRequest(metadata=metadata, audio_bytes=pcm))
            self.assertEqual(bytes_result.transcript, "local test text 1")

            path_result = await client.transcribe(AsrRequest(metadata=metadata, audio_path=str(path)))
            self.assertEqual(path_result.transcript, "local test text 2")

            pcm_24k = b"\x00\x00" * 2400
            metadata_24k = _metadata(sample_rate=24000, bytes_len=len(pcm_24k))
            result_24k = await client.transcribe(AsrRequest(metadata=metadata_24k, audio_bytes=pcm_24k))
            self.assertEqual(result_24k.transcript, "local test text 3")
            self.assertEqual(client._model.sample_rates[-1], 24000)
        finally:
            await client.close()
        ended_at_ms = now_ms()
        type(self).passed += 1
        self.recorder.record_timing(
            {
                "case_id": case_id,
                "provider": "qwen3_local_test_model",
                "latency_ms": ended_at_ms - started_at_ms,
                "queue_wait_ms": None,
                "model_load_ms": None,
                "audio_prepare_ms": None,
                "infer_latency_ms": None,
            }
        )
        self.recorder.write_case(
            case_id,
            _case_payload(
                case_id=case_id,
                provider="qwen3_local_test_model",
                mode="validation",
                started_at_ms=started_at_ms,
                ended_at_ms=ended_at_ms,
                assertions=[
                    "missing_source_rejected",
                    "dual_source_rejected",
                    "audio_bytes_source_accepted",
                    "audio_path_source_accepted",
                    "pcm_24khz_source_accepted",
                ],
                errors=[
                    {"scenario": "missing_source", "code": empty_ctx.exception.code},
                    {"scenario": "dual_source", "code": both_ctx.exception.code},
                ],
            ),
        )
        self.recorder.event(case_id, "case_finished", result="passed")

    async def test_asr_factory(self) -> None:
        case_id = "test_asr_factory"
        type(self).total += 1
        started_at_ms = now_ms()
        self.recorder.event(case_id, "case_started")
        with self.assertRaises(AsrInputError) as default_ctx:
            create_asr_client(None)
        self.assertEqual(default_ctx.exception.code, ASR_INVALID_CONFIG)

        with self.assertRaises(AsrInputError) as unknown_ctx:
            create_asr_client(AsrClientConfig(provider="unknown"))
        self.assertEqual(unknown_ctx.exception.code, ASR_UNSUPPORTED_PROVIDER)

        with self.assertRaises(AsrInputError):
            create_asr_client(AsrClientConfig(provider="qwen3_local"))

        local_model = SequenceLocalTestModel()
        with _patched_load_model(local_model) as patch_state:
            client = create_asr_client(AsrClientConfig(provider="qwen3_local", model_path="local-test-model"))
        self.assertIsInstance(client, Qwen3LocalAsrClient)
        self.assertEqual(patch_state["call_count"], 1)
        await client.close()
        ended_at_ms = now_ms()
        type(self).passed += 1
        self.recorder.record_local_test_call(
            {
                "case_id": case_id,
                "provider": "qwen3_local_test_model",
                "model_load_count": patch_state["call_count"],
                "default_provider_error_code": default_ctx.exception.code,
                "unknown_provider_error_code": unknown_ctx.exception.code,
            }
        )
        self.recorder.record_timing(
            {
                "case_id": case_id,
                "provider": "factory",
                "latency_ms": ended_at_ms - started_at_ms,
                "queue_wait_ms": None,
                "model_load_ms": client.model_load_ms,
                "audio_prepare_ms": None,
                "infer_latency_ms": None,
            }
        )
        self.recorder.write_case(
            case_id,
            _case_payload(
                case_id=case_id,
                provider="factory",
                mode="config",
                started_at_ms=started_at_ms,
                ended_at_ms=ended_at_ms,
                assertions=[
                    "default_provider_requires_model_path",
                    "unknown_provider_rejected",
                    "qwen3_local_requires_model_path",
                    "qwen3_local_loads_on_create",
                ],
                errors=[{"scenario": "unknown_provider", "code": unknown_ctx.exception.code}],
            ),
        )
        self.recorder.event(case_id, "case_finished", result="passed")

    async def test_qwen3_local_queue(self) -> None:
        case_id = "test_qwen3_local_queue"
        type(self).total += 1
        started_at_ms = now_ms()
        self.recorder.event(case_id, "case_started")
        local_model = SequenceLocalTestModel(sleep_s=0.05)
        with _patched_load_model(local_model):
            client = Qwen3LocalAsrClient(Qwen3LocalAsrConfig(model_path="local-test-model", max_queue_size=3))

        try:
            tasks = [
                asyncio.create_task(client.transcribe(_request(f"queue_{index}")))
                for index in range(1, 4)
            ]
            results = await asyncio.gather(*tasks)
            self.assertEqual(local_model.max_active_count, 1)
            self.assertEqual([result.transcript for result in results], [
                "local test text 1",
                "local test text 2",
                "local test text 3",
            ])
            self.assertEqual(
                [result.provider_info.raw["trace_id"] for result in results],
                ["queue_1", "queue_2", "queue_3"],
            )
        finally:
            await client.close()

        blocking_model = BlockingLocalTestModel()
        with _patched_load_model(blocking_model):
            busy_client = Qwen3LocalAsrClient(Qwen3LocalAsrConfig(model_path="local-test-model", max_queue_size=1))

        first_task = asyncio.create_task(busy_client.transcribe(_request("busy_1")))
        try:
            await asyncio.to_thread(blocking_model.started.wait, 2)
            second_task = asyncio.create_task(busy_client.transcribe(_request("busy_2")))
            await asyncio.sleep(0.01)
            with self.assertRaises(AsrProviderError) as busy_ctx:
                await busy_client.transcribe(_request("busy_3"))
            self.assertEqual(busy_ctx.exception.code, ASR_PROVIDER_BUSY)
            self.recorder.event(case_id, "asr_queue_full", provider="qwen3_local", code=busy_ctx.exception.code)
        finally:
            blocking_model.release.set()
            await asyncio.gather(first_task, second_task, return_exceptions=True)
            await busy_client.close()
        ended_at_ms = now_ms()
        type(self).passed += 1
        self.recorder.record_local_test_call(
            {
                "case_id": case_id,
                "provider": "qwen3_local_test_model",
                "max_active_count": local_model.max_active_count,
                "transcripts": [result.transcript for result in results],
                "trace_ids": [result.provider_info.raw["trace_id"] for result in results],
                "queue_full_error_code": busy_ctx.exception.code,
            }
        )
        self.recorder.record_timing(
            {
                "case_id": case_id,
                "provider": "qwen3_local_test_model",
                "latency_ms": ended_at_ms - started_at_ms,
                "queue_wait_ms": max(result.provider_info.raw["queue_wait_ms"] for result in results),
                "model_load_ms": max(result.provider_info.raw["model_load_ms"] for result in results),
                "audio_prepare_ms": max(result.provider_info.raw["audio_prepare_ms"] for result in results),
                "infer_latency_ms": max(result.provider_info.raw["infer_latency_ms"] for result in results),
            }
        )
        self.recorder.write_case(
            case_id,
            _case_payload(
                case_id=case_id,
                provider="qwen3_local_test_model",
                mode="local_test_model",
                started_at_ms=started_at_ms,
                ended_at_ms=ended_at_ms,
                assertions=[
                    "model_calls_are_serial",
                    "requests_complete_in_queue_order",
                    "independent_transcript_and_trace_id",
                    "queue_full_returns_busy",
                ],
                errors=[{"scenario": "queue_full", "code": busy_ctx.exception.code}],
                extra={
                    "max_active_count": local_model.max_active_count,
                    "transcripts": [result.transcript for result in results],
                },
            ),
        )
        self.recorder.event(case_id, "case_finished", result="passed")

    async def test_qwen3_local_cancel_close(self) -> None:
        case_id = "test_qwen3_local_cancel_close"
        type(self).total += 1
        started_at_ms = now_ms()
        self.recorder.event(case_id, "case_started")
        blocking_model = BlockingLocalTestModel()
        with _patched_load_model(blocking_model):
            client = Qwen3LocalAsrClient(Qwen3LocalAsrConfig(model_path="local-test-model", max_queue_size=2))

        first_task = asyncio.create_task(client.transcribe(_request("cancel_1")))
        try:
            await asyncio.to_thread(blocking_model.started.wait, 2)
            queued_task = asyncio.create_task(client.transcribe(_request("cancel_2")))
            await asyncio.sleep(0.01)
            queued_task.cancel()
            with self.assertRaises(asyncio.CancelledError):
                await queued_task
            self.recorder.event(case_id, "asr_job_cancelled", trace_id="cancel_2")

            blocking_model.release.set()
            first_result = await first_task
            await asyncio.sleep(0.01)
            self.assertEqual(first_result.transcript, "blocked local test text 1")
            self.assertEqual(blocking_model.calls, 1)

            await client.close(drain=True)
            self.assertIsNotNone(client._worker_task)
            self.assertTrue(client._worker_task.done())

            with self.assertRaises(AsrProviderError) as closed_ctx:
                await client.transcribe(_request("closed_1"))
            self.assertEqual(closed_ctx.exception.code, ASR_CLIENT_CLOSED)
            self.recorder.event(case_id, "asr_client_closed", code=closed_ctx.exception.code)
        finally:
            blocking_model.release.set()
            await asyncio.gather(first_task, return_exceptions=True)
            await client.close(drain=False)
        ended_at_ms = now_ms()
        type(self).passed += 1
        self.recorder.record_local_test_call(
            {
                "case_id": case_id,
                "provider": "qwen3_local_test_model",
                "cancelled_trace_id": "cancel_2",
                "model_calls": blocking_model.calls,
                "closed_error_code": closed_ctx.exception.code,
            }
        )
        self.recorder.record_timing(
            {
                "case_id": case_id,
                "provider": "qwen3_local_test_model",
                "latency_ms": ended_at_ms - started_at_ms,
                "queue_wait_ms": first_result.provider_info.raw["queue_wait_ms"],
                "model_load_ms": first_result.provider_info.raw["model_load_ms"],
                "audio_prepare_ms": first_result.provider_info.raw["audio_prepare_ms"],
                "infer_latency_ms": first_result.provider_info.raw["infer_latency_ms"],
            }
        )
        self.recorder.write_case(
            case_id,
            _case_payload(
                case_id=case_id,
                provider="qwen3_local_test_model",
                mode="local_test_model",
                started_at_ms=started_at_ms,
                ended_at_ms=ended_at_ms,
                assertions=[
                    "queued_task_cancelled",
                    "worker_skips_cancelled_job",
                    "close_stops_worker",
                    "transcribe_after_close_rejected",
                ],
                errors=[{"scenario": "after_close", "code": closed_ctx.exception.code}],
                extra={"model_calls": blocking_model.calls},
            ),
        )
        self.recorder.event(case_id, "case_finished", result="passed")


class AsrClientConfigTests(unittest.TestCase):
    def test_load_asr_client_config_example(self) -> None:
        config = load_asr_client_config()
        self.assertEqual(config.provider, "qwen3_local")


async def _unlink_path(path: Path) -> None:
    path.unlink(missing_ok=True)


def _client_with_model(model: Any) -> Qwen3LocalAsrClient:
    with _patched_load_model(model):
        return Qwen3LocalAsrClient(Qwen3LocalAsrConfig(model_path="local-test-model", max_queue_size=2))


class _patched_load_model:
    def __init__(self, model: Any) -> None:
        self.model = model
        self.state = {"call_count": 0}
        self.original = Qwen3LocalAsrClient._load_model

    def __enter__(self) -> dict[str, int]:
        model = self.model
        state = self.state

        def replacement(instance: Qwen3LocalAsrClient) -> Any:
            state["call_count"] += 1
            return model

        Qwen3LocalAsrClient._load_model = replacement
        return state

    def __exit__(self, exc_type: object, exc: object, traceback: object) -> None:
        Qwen3LocalAsrClient._load_model = self.original


def _case_payload(
    *,
    case_id: str,
    provider: str,
    mode: str,
    started_at_ms: int,
    ended_at_ms: int,
    assertions: list[str],
    errors: list[dict[str, str]],
    extra: dict[str, Any] | None = None,
) -> dict[str, Any]:
    return {
        "case_id": case_id,
        "suite": "clients/asr_client",
        "result": "passed",
        "started_at_ms": started_at_ms,
        "ended_at_ms": ended_at_ms,
        "duration_ms": ended_at_ms - started_at_ms,
        "provider": provider,
        "mode": mode,
        "assertions": [{"name": assertion, "result": "passed"} for assertion in assertions],
        "errors": errors,
        **(extra or {}),
    }
