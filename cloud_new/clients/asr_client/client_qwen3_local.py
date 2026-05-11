from __future__ import annotations

import asyncio
import contextlib
from dataclasses import dataclass
from pathlib import Path
from typing import Any

from .audio_input import load_float32_mono_audio, validate_audio_source
from .errors import (
    ASR_CLIENT_CLOSED,
    ASR_INVALID_CONFIG,
    ASR_PROVIDER_BUSY,
    ASR_PROVIDER_ERROR,
    AsrInputError,
    AsrProviderError,
)
from .time_utils import now_ms
from .types import AsrProviderInfo, AsrRequest, AsrResult, AsrTiming


@dataclass(frozen=True)
class Qwen3LocalAsrConfig:
    model_path: str | None = None
    device_map: str = "cuda:0"
    dtype: str = "bfloat16"
    language: str | None = None
    max_new_tokens: int = 256
    max_queue_size: int = 2


@dataclass
class _AsrJob:
    request: AsrRequest
    future: asyncio.Future[AsrResult]
    enqueued_at_ms: int


@dataclass(frozen=True)
class _StopJob:
    pass


class Qwen3LocalAsrClient:
    provider = "qwen3_local"

    def __init__(self, config: Qwen3LocalAsrConfig | None = None) -> None:
        self.config = config or Qwen3LocalAsrConfig()
        if self.config.max_queue_size < 1:
            raise AsrInputError(
                ASR_INVALID_CONFIG,
                "qwen3_local max_queue_size must be >= 1",
                provider=self.provider,
            )
        model_load_started_at_ms = now_ms()
        self._model: Any = self._load_model()
        self.model_load_ms = now_ms() - model_load_started_at_ms
        self.model_loaded_at_ms = now_ms()
        self._queue: asyncio.Queue[_AsrJob | _StopJob] | None = None
        self._worker_task: asyncio.Task[None] | None = None
        self._closing = False

    async def transcribe(self, request: AsrRequest) -> AsrResult:
        if self._closing:
            raise AsrProviderError(
                ASR_CLIENT_CLOSED,
                "qwen3_local ASR client is closing",
                provider=self.provider,
            )

        validate_audio_source(request, provider=self.provider)
        self._ensure_worker()

        loop = asyncio.get_running_loop()
        future: asyncio.Future[AsrResult] = loop.create_future()
        job = _AsrJob(request=request, future=future, enqueued_at_ms=now_ms())

        assert self._queue is not None
        try:
            self._queue.put_nowait(job)
        except asyncio.QueueFull as exc:
            raise AsrProviderError(
                ASR_PROVIDER_BUSY,
                "qwen3_local ASR queue is full",
                provider=self.provider,
            ) from exc

        try:
            return await future
        except asyncio.CancelledError:
            future.cancel()
            raise

    async def close(self, *, drain: bool = True, timeout_s: float = 10.0) -> None:
        self._closing = True
        if self._queue is None or self._worker_task is None:
            return
        if self._worker_task.done():
            return

        try:
            if drain:
                await asyncio.wait_for(self._queue.join(), timeout=timeout_s)
            else:
                self._fail_pending_jobs()

            await self._queue.put(_StopJob())
            await asyncio.wait_for(self._worker_task, timeout=timeout_s)
        except asyncio.TimeoutError:
            self._worker_task.cancel()
            with contextlib.suppress(asyncio.CancelledError):
                await self._worker_task
            raise

    def _ensure_worker(self) -> None:
        if self._queue is None:
            self._queue = asyncio.Queue(maxsize=self.config.max_queue_size)
        if self._worker_task is None or self._worker_task.done():
            self._worker_task = asyncio.create_task(self._worker_loop())

    async def _worker_loop(self) -> None:
        assert self._queue is not None
        while True:
            job = await self._queue.get()
            try:
                if isinstance(job, _StopJob):
                    break
                if job.future.cancelled():
                    continue

                result = await asyncio.to_thread(self._transcribe_sync, self._model, job)
                if not job.future.cancelled():
                    job.future.set_result(result)
            except asyncio.CancelledError:
                raise
            except Exception as exc:
                if not job.future.cancelled():
                    job.future.set_exception(exc)
            finally:
                self._queue.task_done()

    def _transcribe_sync(self, model: Any, job: _AsrJob) -> AsrResult:
        request = job.request
        audio_prepare_started_at_ms = now_ms()
        audio = load_float32_mono_audio(request, provider=self.provider)
        infer_started_at_ms = now_ms()
        try:
            results = model.transcribe(
                audio=(audio.samples, audio.sample_rate),
                language=self.config.language,
            )
        except Exception as exc:
            raise AsrProviderError(
                ASR_PROVIDER_ERROR,
                f"Qwen3 local ASR inference failed: {exc}",
                provider=self.provider,
            ) from exc
        infer_ended_at_ms = now_ms()

        audio_prepare_ms = infer_started_at_ms - audio_prepare_started_at_ms
        infer_latency_ms = infer_ended_at_ms - infer_started_at_ms
        queue_wait_ms = audio_prepare_started_at_ms - job.enqueued_at_ms
        return AsrResult(
            transcript=_extract_text(results).strip(),
            segments=[],
            confidence=None,
            timing=AsrTiming(
                started_at_ms=job.enqueued_at_ms,
                ended_at_ms=infer_ended_at_ms,
                latency_ms=infer_ended_at_ms - job.enqueued_at_ms,
                provider_latency_ms=infer_latency_ms,
            ),
            provider_info=AsrProviderInfo(
                provider=self.provider,
                model=self.config.model_path,
                request_id=None,
                raw={
                    "trace_id": request.trace_id,
                    "queue_wait_ms": queue_wait_ms,
                    "audio_prepare_ms": audio_prepare_ms,
                    "infer_latency_ms": infer_latency_ms,
                    "model_load_ms": self.model_load_ms,
                    "model_loaded_at_ms": self.model_loaded_at_ms,
                    "audio_duration_ms": request.metadata.duration_ms,
                    "bytes_len": request.metadata.bytes_len,
                    "language": self.config.language,
                    "sample_rate": audio.sample_rate,
                    "result_count": len(results) if hasattr(results, "__len__") else None,
                },
            ),
        )

    def _load_model(self) -> Any:
        if not self.config.model_path:
            raise AsrInputError(
                ASR_INVALID_CONFIG,
                "qwen3_local model_path must be configured explicitly",
                provider=self.provider,
            )

        model_path = Path(self.config.model_path)
        if not model_path.exists():
            raise AsrInputError(
                ASR_INVALID_CONFIG,
                f"Qwen3 local ASR model path not found: {self.config.model_path}",
                provider=self.provider,
            )

        try:
            import torch
            from qwen_asr import Qwen3ASRModel
        except Exception as exc:
            raise AsrProviderError(
                ASR_PROVIDER_ERROR,
                "qwen_asr and torch are required for qwen3_local ASR",
                provider=self.provider,
                raw={"error": str(exc)},
            ) from exc

        try:
            return Qwen3ASRModel.from_pretrained(
                self.config.model_path,
                dtype=_resolve_torch_dtype(torch, self.config.dtype),
                device_map=self.config.device_map,
                max_new_tokens=self.config.max_new_tokens,
            )
        except Exception as exc:
            raise AsrProviderError(
                ASR_PROVIDER_ERROR,
                f"Qwen3 local ASR model load failed: {exc}",
                provider=self.provider,
            ) from exc

    def _fail_pending_jobs(self) -> None:
        assert self._queue is not None
        while True:
            try:
                job = self._queue.get_nowait()
            except asyncio.QueueEmpty:
                return

            try:
                if isinstance(job, _StopJob):
                    continue
                if not job.future.done():
                    job.future.set_exception(
                        AsrProviderError(
                            ASR_CLIENT_CLOSED,
                            "qwen3_local ASR client is closing",
                            provider=self.provider,
                        )
                    )
            finally:
                self._queue.task_done()


def _resolve_torch_dtype(torch_module: Any, dtype: str) -> Any:
    normalized = (dtype or "").strip().lower()
    if normalized in {"bf16", "bfloat16"}:
        return torch_module.bfloat16
    if normalized in {"fp16", "float16", "half"}:
        return torch_module.float16
    if normalized in {"fp32", "float32"}:
        return torch_module.float32
    raise AsrProviderError(
        ASR_PROVIDER_ERROR,
        f"unsupported Qwen3 local ASR dtype: {dtype}",
        provider=Qwen3LocalAsrClient.provider,
    )


def _extract_text(results: Any) -> str:
    if not results:
        return ""
    first = results[0]
    if isinstance(first, dict):
        value = first.get("text")
        return value if isinstance(value, str) else ""
    value = getattr(first, "text", "")
    return value if isinstance(value, str) else ""
