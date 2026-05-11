from __future__ import annotations

import asyncio
import contextlib
import shutil
import uuid
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any

from .errors import (
    TTS_CLIENT_CLOSED,
    TTS_INVALID_CONFIG,
    TTS_OUTPUT_EMPTY,
    TTS_PROVIDER_BUSY,
    TTS_PROVIDER_ERROR,
    TtsInputError,
    TtsProviderError,
)
from .time_utils import now_ms
from .types import TtsAudioRef, TtsProviderInfo, TtsRequest, TtsResult, TtsTiming
from .validation import validate_audio_ref, validate_tts_request


DEFAULT_INSTRUCT_TEXT = "You are a helpful assistant. 请用广东话表达。<|endofprompt|>"


@dataclass(frozen=True)
class FunCosyVoice3VoicePreset:
    voice_id: str
    prompt_wav_path: str
    prompt_text: str


@dataclass(frozen=True)
class FunCosyVoice3GradioTtsConfig:
    url: str
    default_voice_id: str
    seed: int = 0
    max_text_chars: int | None = 200
    max_queue_size: int = 2
    timeout_s: float = 60.0
    voices: dict[str, FunCosyVoice3VoicePreset] = field(default_factory=dict)


@dataclass
class _TtsJob:
    request: TtsRequest
    future: asyncio.Future[TtsResult]
    enqueued_at_ms: int


@dataclass(frozen=True)
class _StopJob:
    pass


class FunCosyVoice3GradioTtsClient:
    provider = "fun_cosyvoice3_gradio"
    model = "Fun-CosyVoice3-0.5B"
    mode = "3s极速复刻"

    def __init__(self, config: FunCosyVoice3GradioTtsConfig) -> None:
        self.config = config
        self._validate_config()
        self._queue: asyncio.Queue[_TtsJob | _StopJob] | None = None
        self._worker_task: asyncio.Task[None] | None = None
        self._closing = False
        self._client: Any | None = None
        self._client_lock = asyncio.Lock()

    async def synthesize(self, request: TtsRequest) -> TtsResult:
        if self._closing:
            raise TtsProviderError(
                TTS_CLIENT_CLOSED,
                "fun_cosyvoice3_gradio TTS client is closing",
                provider=self.provider,
            )

        validate_tts_request(request, provider=self.provider, max_text_chars=self.config.max_text_chars)
        self._ensure_worker()

        loop = asyncio.get_running_loop()
        future: asyncio.Future[TtsResult] = loop.create_future()
        job = _TtsJob(request=request, future=future, enqueued_at_ms=now_ms())

        assert self._queue is not None
        try:
            self._queue.put_nowait(job)
        except asyncio.QueueFull as exc:
            raise TtsProviderError(
                TTS_PROVIDER_BUSY,
                "fun_cosyvoice3_gradio TTS queue is full",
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
            self._client = None
            return
        if self._worker_task.done():
            self._client = None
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
        finally:
            self._client = None

    def _validate_config(self) -> None:
        if not self.config.url or not self.config.url.strip():
            raise TtsInputError(TTS_INVALID_CONFIG, "CosyVoice3 Gradio url must be configured", provider=self.provider)
        if self.config.max_queue_size < 1:
            raise TtsInputError(
                TTS_INVALID_CONFIG,
                "fun_cosyvoice3_gradio max_queue_size must be >= 1",
                provider=self.provider,
            )
        if self.config.timeout_s <= 0:
            raise TtsInputError(
                TTS_INVALID_CONFIG,
                "fun_cosyvoice3_gradio timeout_s must be > 0",
                provider=self.provider,
            )
        if not self.config.default_voice_id:
            raise TtsInputError(
                TTS_INVALID_CONFIG,
                "fun_cosyvoice3_gradio default_voice_id must be configured",
                provider=self.provider,
            )
        if self.config.default_voice_id not in self.config.voices:
            raise TtsInputError(
                TTS_INVALID_CONFIG,
                f"default TTS voice preset not found: {self.config.default_voice_id}",
                provider=self.provider,
            )
        for voice_id, preset in self.config.voices.items():
            if not voice_id or voice_id != preset.voice_id:
                raise TtsInputError(
                    TTS_INVALID_CONFIG,
                    f"invalid TTS voice preset id: {voice_id}",
                    provider=self.provider,
                )
            if not preset.prompt_text.strip():
                raise TtsInputError(
                    TTS_INVALID_CONFIG,
                    f"TTS voice prompt_text must be configured: {voice_id}",
                    provider=self.provider,
                )
            prompt_path = Path(preset.prompt_wav_path)
            if not prompt_path.is_file():
                raise TtsInputError(
                    TTS_INVALID_CONFIG,
                    f"TTS voice prompt_wav_path not found: {preset.prompt_wav_path}",
                    provider=self.provider,
                )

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

                async with self._client_lock:
                    result = await asyncio.to_thread(self._synthesize_sync, job)
                if not job.future.cancelled():
                    job.future.set_result(result)
            except asyncio.CancelledError:
                raise
            except Exception as exc:
                if not job.future.cancelled():
                    job.future.set_exception(exc)
            finally:
                self._queue.task_done()

    def _synthesize_sync(self, job: _TtsJob) -> TtsResult:
        request = job.request
        voice_id = request.voice.voice_id or self.config.default_voice_id
        preset = self.config.voices.get(voice_id)
        if preset is None:
            raise TtsInputError(TTS_INVALID_CONFIG, f"TTS voice preset not found: {voice_id}", provider=self.provider)

        prompt_text = request.voice.prompt_text or preset.prompt_text
        client = self._get_client()
        provider_started_at_ms = now_ms()
        try:
            result = client.predict(
                tts_text=request.text.strip(),
                mode_checkbox_group=self.mode,
                prompt_text=prompt_text,
                prompt_wav_upload=self._handle_file(preset.prompt_wav_path),
                prompt_wav_record=self._handle_file(preset.prompt_wav_path),
                instruct_text=DEFAULT_INSTRUCT_TEXT,
                seed=self.config.seed,
                stream="false",
                api_name="/generate_audio",
            )
        except Exception as exc:
            raise TtsProviderError(
                TTS_PROVIDER_ERROR,
                f"CosyVoice3 Gradio TTS request failed: {exc}",
                provider=self.provider,
            ) from exc
        provider_ended_at_ms = now_ms()

        audio = self._build_audio_ref(result, request)
        validate_audio_ref(audio, provider=self.provider)
        return TtsResult(
            audio=audio,
            timing=TtsTiming(
                started_at_ms=job.enqueued_at_ms,
                ended_at_ms=provider_ended_at_ms,
                latency_ms=provider_ended_at_ms - job.enqueued_at_ms,
                provider_latency_ms=provider_ended_at_ms - provider_started_at_ms,
            ),
            provider_info=TtsProviderInfo(
                provider=self.provider,
                model=self.model,
                voice_id=voice_id,
                request_id=None,
                raw={
                    "trace_id": request.trace_id,
                    "queue_wait_ms": provider_started_at_ms - job.enqueued_at_ms,
                    "mode": self.mode,
                    "seed": self.config.seed,
                    "prompt_text": prompt_text,
                    "prompt_wav_path": preset.prompt_wav_path,
                    "result_type": type(result).__name__,
                },
            ),
        )

    def _get_client(self) -> Any:
        if self._client is not None:
            return self._client
        try:
            from gradio_client import Client
        except Exception as exc:
            raise TtsProviderError(
                TTS_PROVIDER_ERROR,
                "gradio_client is required for fun_cosyvoice3_gradio TTS",
                provider=self.provider,
                raw={"error": str(exc)},
            ) from exc
        self._client = Client(self.config.url, httpx_kwargs={"timeout": self.config.timeout_s})
        return self._client

    def _handle_file(self, path: str) -> Any:
        try:
            from gradio_client import handle_file
        except Exception as exc:
            raise TtsProviderError(
                TTS_PROVIDER_ERROR,
                "gradio_client handle_file is required for fun_cosyvoice3_gradio TTS",
                provider=self.provider,
                raw={"error": str(exc)},
            ) from exc
        return handle_file(path)

    def _build_audio_ref(self, result: Any, request: TtsRequest) -> TtsAudioRef:
        source_path = _extract_audio_path(result)
        if not source_path:
            raise TtsProviderError(
                TTS_OUTPUT_EMPTY,
                "CosyVoice3 Gradio TTS returned no audio path",
                provider=self.provider,
                raw={"result": repr(result)},
            )

        if request.output.mode == "file":
            assert request.output.output_dir is not None
            output_dir = Path(request.output.output_dir)
            output_dir.mkdir(parents=True, exist_ok=True)
            suffix = Path(source_path).suffix or ".wav"
            output_path = output_dir / f"tts_{uuid.uuid4().hex}{suffix}"
            shutil.copyfile(source_path, output_path)
            return TtsAudioRef(path=str(output_path), format="wav", mime_type="audio/wav")

        try:
            audio_bytes = Path(source_path).read_bytes()
        except OSError as exc:
            raise TtsProviderError(
                TTS_PROVIDER_ERROR,
                f"CosyVoice3 Gradio TTS output file cannot be read: {source_path}",
                provider=self.provider,
            ) from exc
        return TtsAudioRef(bytes_data=audio_bytes, format="wav", mime_type="audio/wav")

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
                        TtsProviderError(
                            TTS_CLIENT_CLOSED,
                            "fun_cosyvoice3_gradio TTS client is closing",
                            provider=self.provider,
                        )
                    )
            finally:
                self._queue.task_done()


def _extract_audio_path(result: Any) -> str | None:
    if isinstance(result, str):
        return result
    if isinstance(result, dict):
        for key in ("path", "name"):
            value = result.get(key)
            if isinstance(value, str):
                return value
        for value in result.values():
            path = _extract_audio_path(value)
            if path:
                return path
        return None
    if isinstance(result, (list, tuple)):
        for value in result:
            path = _extract_audio_path(value)
            if path:
                return path
    path = getattr(result, "path", None) or getattr(result, "name", None)
    return path if isinstance(path, str) else None
