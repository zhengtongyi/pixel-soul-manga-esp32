from __future__ import annotations

import asyncio
import contextlib
import json
import uuid
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any
from urllib import error, request

from .errors import (
    TTS_CLIENT_CLOSED,
    TTS_INVALID_CONFIG,
    TTS_PROVIDER_BUSY,
    TTS_PROVIDER_ERROR,
    TtsInputError,
    TtsProviderError,
)
from .time_utils import now_ms
from .types import TtsAudioRef, TtsProviderInfo, TtsRequest, TtsResult, TtsTiming
from .validation import validate_audio_ref, validate_tts_request


@dataclass(frozen=True)
class GptSovitsVoicePreset:
    voice_id: str
    refer_wav_path: str
    prompt_text: str
    prompt_language: str = "zh"


@dataclass(frozen=True)
class GptSovitsApiTtsConfig:
    base_url: str = "http://127.0.0.1:9880"
    gpt_path: str = "GPT_SoVITS/pretrained_models/s1v3.ckpt"
    sovits_path: str = "GPT_SoVITS/pretrained_models/v2Pro/s2Gv2ProPlus.pth"
    model_version: str = "v2ProPlus"
    default_voice_id: str | None = None
    default_text_language: str = "zh"
    top_k: int = 15
    top_p: float = 1.0
    temperature: float = 1.0
    speed: float = 1.0
    cut_punc: str = ""
    sample_steps: int = 32
    if_sr: bool = False
    default_format: str = "wav"
    max_text_chars: int | None = 200
    max_queue_size: int = 1
    timeout_s: float = 240.0
    voices: dict[str, GptSovitsVoicePreset] = field(default_factory=dict)


@dataclass
class _TtsJob:
    request: TtsRequest
    future: asyncio.Future[TtsResult]
    enqueued_at_ms: int


@dataclass(frozen=True)
class _StopJob:
    pass


class GptSovitsApiTtsClient:
    provider = "gpt_sovits_api"

    def __init__(self, config: GptSovitsApiTtsConfig | None = None) -> None:
        self.config = config or GptSovitsApiTtsConfig()
        self._validate_config()
        self._queue: asyncio.Queue[_TtsJob | _StopJob] | None = None
        self._worker_task: asyncio.Task[None] | None = None
        self._closing = False
        self._request_lock = asyncio.Lock()

    async def synthesize(self, request_obj: TtsRequest) -> TtsResult:
        if self._closing:
            raise TtsProviderError(
                TTS_CLIENT_CLOSED,
                "gpt_sovits_api TTS client is closing",
                provider=self.provider,
            )

        validate_tts_request(request_obj, provider=self.provider, max_text_chars=self.config.max_text_chars)
        self._ensure_worker()

        loop = asyncio.get_running_loop()
        future: asyncio.Future[TtsResult] = loop.create_future()
        job = _TtsJob(request=request_obj, future=future, enqueued_at_ms=now_ms())

        assert self._queue is not None
        try:
            self._queue.put_nowait(job)
        except asyncio.QueueFull as exc:
            raise TtsProviderError(
                TTS_PROVIDER_BUSY,
                "gpt_sovits_api TTS queue is full",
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

    def _validate_config(self) -> None:
        if not self.config.base_url.strip():
            raise TtsInputError(TTS_INVALID_CONFIG, "gpt_sovits_api base_url must be configured", provider=self.provider)
        if not self.config.gpt_path.strip():
            raise TtsInputError(TTS_INVALID_CONFIG, "gpt_sovits_api gpt_path must be configured", provider=self.provider)
        if not self.config.sovits_path.strip():
            raise TtsInputError(TTS_INVALID_CONFIG, "gpt_sovits_api sovits_path must be configured", provider=self.provider)
        if self.config.max_queue_size < 1:
            raise TtsInputError(
                TTS_INVALID_CONFIG,
                "gpt_sovits_api max_queue_size must be >= 1",
                provider=self.provider,
            )
        if self.config.timeout_s <= 0:
            raise TtsInputError(
                TTS_INVALID_CONFIG,
                "gpt_sovits_api timeout_s must be > 0",
                provider=self.provider,
            )
        if not self.config.default_voice_id:
            raise TtsInputError(
                TTS_INVALID_CONFIG,
                "gpt_sovits_api default_voice_id must be configured",
                provider=self.provider,
            )
        if self.config.default_voice_id not in self.config.voices:
            raise TtsInputError(
                TTS_INVALID_CONFIG,
                f"default GPT-SoVITS voice preset not found: {self.config.default_voice_id}",
                provider=self.provider,
            )
        for voice_id, preset in self.config.voices.items():
            if not voice_id or voice_id != preset.voice_id:
                raise TtsInputError(
                    TTS_INVALID_CONFIG,
                    f"invalid GPT-SoVITS voice preset id: {voice_id}",
                    provider=self.provider,
                )
            if not preset.refer_wav_path.strip():
                raise TtsInputError(
                    TTS_INVALID_CONFIG,
                    f"GPT-SoVITS refer_wav_path must be configured: {voice_id}",
                    provider=self.provider,
                )
            if not preset.prompt_text.strip():
                raise TtsInputError(
                    TTS_INVALID_CONFIG,
                    f"GPT-SoVITS prompt_text must be configured: {voice_id}",
                    provider=self.provider,
                )
            if not preset.prompt_language.strip():
                raise TtsInputError(
                    TTS_INVALID_CONFIG,
                    f"GPT-SoVITS prompt_language must be configured: {voice_id}",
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

                async with self._request_lock:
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
        request_obj = job.request
        voice_id = request_obj.voice.voice_id or self.config.default_voice_id
        assert voice_id is not None
        preset = self.config.voices.get(voice_id)
        if preset is None:
            raise TtsInputError(TTS_INVALID_CONFIG, f"GPT-SoVITS voice preset not found: {voice_id}", provider=self.provider)

        payload = self._build_payload(request_obj, preset)
        provider_started_at_ms = now_ms()
        audio_bytes, response_content_type = self._post_tts(payload)
        audio = self._build_audio_ref(audio_bytes, request_obj)
        validate_audio_ref(audio, provider=self.provider)
        provider_ended_at_ms = now_ms()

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
                model=self.config.model_version,
                voice_id=voice_id,
                request_id=None,
                raw={
                    "trace_id": request_obj.trace_id,
                    "queue_wait_ms": provider_started_at_ms - job.enqueued_at_ms,
                    "base_url": self.config.base_url,
                    "gpt_path": self.config.gpt_path,
                    "sovits_path": self.config.sovits_path,
                    "request": payload,
                    "response_content_type": response_content_type,
                    "bytes_len": len(audio_bytes),
                },
            ),
        )

    def _build_payload(self, request_obj: TtsRequest, preset: GptSovitsVoicePreset) -> dict[str, Any]:
        return {
            "refer_wav_path": preset.refer_wav_path,
            "prompt_text": request_obj.voice.prompt_text or preset.prompt_text,
            "prompt_language": preset.prompt_language,
            "text": request_obj.text.strip(),
            "text_language": request_obj.voice.language or self.config.default_text_language,
            "cut_punc": self.config.cut_punc,
            "top_k": self.config.top_k,
            "top_p": self.config.top_p,
            "temperature": self.config.temperature,
            "speed": request_obj.voice.speed if request_obj.voice.speed is not None else self.config.speed,
            "inp_refs": [],
            "sample_steps": self.config.sample_steps,
            "if_sr": self.config.if_sr,
        }

    def _post_tts(self, payload: dict[str, Any]) -> tuple[bytes, str | None]:
        req = request.Request(
            self._tts_url(),
            data=json.dumps(payload, ensure_ascii=False).encode("utf-8"),
            headers={"Content-Type": "application/json", "Accept": "audio/*, application/json"},
            method="POST",
        )
        try:
            with request.urlopen(req, timeout=self.config.timeout_s) as resp:
                content_type = resp.headers.get("Content-Type")
                data = resp.read()
        except error.HTTPError as exc:
            message = exc.read().decode("utf-8", errors="replace")
            raise TtsProviderError(
                TTS_PROVIDER_ERROR,
                f"GPT-SoVITS API request failed: {exc.code} {_error_message(message)}",
                provider=self.provider,
            ) from exc
        except OSError as exc:
            raise TtsProviderError(TTS_PROVIDER_ERROR, f"GPT-SoVITS API request failed: {exc}", provider=self.provider) from exc

        if not data:
            raise TtsProviderError(TTS_PROVIDER_ERROR, "GPT-SoVITS API returned empty response", provider=self.provider)
        if _is_json_response(content_type, data):
            raise TtsProviderError(
                TTS_PROVIDER_ERROR,
                f"GPT-SoVITS API returned JSON instead of audio: {_error_message(data.decode('utf-8', errors='replace'))}",
                provider=self.provider,
            )
        return data, content_type

    def _build_audio_ref(self, audio_bytes: bytes, request_obj: TtsRequest) -> TtsAudioRef:
        audio_format = (self.config.default_format or "wav").strip().lower()
        if request_obj.output.mode == "file":
            assert request_obj.output.output_dir is not None
            output_dir = Path(request_obj.output.output_dir)
            output_dir.mkdir(parents=True, exist_ok=True)
            suffix = "." + audio_format if audio_format else ".wav"
            output_path = output_dir / f"tts_{uuid.uuid4().hex}{suffix}"
            output_path.write_bytes(audio_bytes)
            return TtsAudioRef(path=str(output_path), format=audio_format, mime_type=_audio_mime_type(audio_format))
        return TtsAudioRef(bytes_data=audio_bytes, format=audio_format, mime_type=_audio_mime_type(audio_format))

    def _tts_url(self) -> str:
        return self.config.base_url.rstrip("/") + "/"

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
                            "gpt_sovits_api TTS client is closing",
                            provider=self.provider,
                        )
                    )
            finally:
                self._queue.task_done()


def _audio_mime_type(audio_format: str) -> str:
    normalized = audio_format.strip().lower()
    if normalized == "wav":
        return "audio/wav"
    if normalized == "ogg":
        return "audio/ogg"
    if normalized == "aac":
        return "audio/aac"
    return f"audio/{normalized or 'wav'}"


def _is_json_response(content_type: str | None, data: bytes) -> bool:
    if content_type and "json" in content_type.lower():
        return True
    stripped = data.lstrip()
    return stripped.startswith(b"{") or stripped.startswith(b"[")


def _error_message(text: str) -> str:
    try:
        parsed = json.loads(text)
    except json.JSONDecodeError:
        return text[:500]
    if isinstance(parsed, dict):
        message = parsed.get("message") or parsed.get("detail") or parsed.get("error")
        if message is not None:
            return str(message)
    return str(parsed)[:500]
