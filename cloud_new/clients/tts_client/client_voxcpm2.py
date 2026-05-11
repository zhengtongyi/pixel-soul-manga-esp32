from __future__ import annotations

import ast
import asyncio
import contextlib
import io
import json
import mimetypes
import shutil
import uuid
import wave
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any
from urllib import error, request
from urllib.parse import quote, urljoin, urlparse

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


@dataclass(frozen=True)
class VoxCpm2VoicePreset:
    voice_id: str
    reference_wav_path: str | None = None
    reference_wav_url: str | None = None
    prompt_text: str | None = None


@dataclass(frozen=True)
class VoxCpm2TtsConfig:
    base_url: str = "https://openbmb-voxcpm2-demo.ms.show/"
    default_voice_id: str | None = None
    mcp_tool_name: str = "generate_tts_audio"
    default_format: str = "wav"
    control_instruction: str = ""
    use_prompt_text: bool = False
    cfg_value: float = 1.0
    do_normalize: bool = True
    denoise: bool = False
    upload_files: bool = True
    min_prompt_sample_rate: int | None = 16000
    max_text_chars: int | None = 200
    max_queue_size: int = 2
    timeout_s: float = 240.0
    voices: dict[str, VoxCpm2VoicePreset] = field(default_factory=dict)


@dataclass
class _TtsJob:
    request: TtsRequest
    future: asyncio.Future[TtsResult]
    enqueued_at_ms: int


@dataclass(frozen=True)
class _StopJob:
    pass


class VoxCpm2TtsClient:
    provider = "voxcpm2"
    model = "VoxCPM2-Demo"

    def __init__(self, config: VoxCpm2TtsConfig | None = None) -> None:
        self.config = config or VoxCpm2TtsConfig()
        self._validate_config()
        self._queue: asyncio.Queue[_TtsJob | _StopJob] | None = None
        self._worker_task: asyncio.Task[None] | None = None
        self._closing = False
        self._mcp_initialized = False
        self._mcp_lock = asyncio.Lock()

    async def synthesize(self, request: TtsRequest) -> TtsResult:
        if self._closing:
            raise TtsProviderError(TTS_CLIENT_CLOSED, "voxcpm2 TTS client is closing", provider=self.provider)

        validate_tts_request(request, provider=self.provider, max_text_chars=self.config.max_text_chars)
        self._ensure_worker()

        loop = asyncio.get_running_loop()
        future: asyncio.Future[TtsResult] = loop.create_future()
        job = _TtsJob(request=request, future=future, enqueued_at_ms=now_ms())

        assert self._queue is not None
        try:
            self._queue.put_nowait(job)
        except asyncio.QueueFull as exc:
            raise TtsProviderError(TTS_PROVIDER_BUSY, "voxcpm2 TTS queue is full", provider=self.provider) from exc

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
            raise TtsInputError(TTS_INVALID_CONFIG, "voxcpm2 base_url must be configured", provider=self.provider)
        if not self.config.mcp_tool_name.strip():
            raise TtsInputError(TTS_INVALID_CONFIG, "voxcpm2 mcp_tool_name must be configured", provider=self.provider)
        if self.config.max_queue_size < 1:
            raise TtsInputError(TTS_INVALID_CONFIG, "voxcpm2 max_queue_size must be >= 1", provider=self.provider)
        if self.config.timeout_s <= 0:
            raise TtsInputError(TTS_INVALID_CONFIG, "voxcpm2 timeout_s must be > 0", provider=self.provider)
        if self.config.default_voice_id and self.config.default_voice_id not in self.config.voices:
            raise TtsInputError(
                TTS_INVALID_CONFIG,
                f"default VoxCPM2 voice preset not found: {self.config.default_voice_id}",
                provider=self.provider,
            )
        for voice_id, preset in self.config.voices.items():
            if voice_id != preset.voice_id:
                raise TtsInputError(TTS_INVALID_CONFIG, f"invalid VoxCPM2 voice preset id: {voice_id}", provider=self.provider)
            if not preset.reference_wav_path and not preset.reference_wav_url:
                raise TtsInputError(
                    TTS_INVALID_CONFIG,
                    f"VoxCPM2 voice reference audio is required: {voice_id}",
                    provider=self.provider,
                )
            if preset.reference_wav_path and not Path(preset.reference_wav_path).is_file():
                raise TtsInputError(
                    TTS_INVALID_CONFIG,
                    f"VoxCPM2 reference_wav_path not found: {preset.reference_wav_path}",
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

                async with self._mcp_lock:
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
        preset = self._select_voice(request_obj)
        session_id = "mcp" + uuid.uuid4().hex[:12]
        arguments = self._build_arguments(request_obj, preset)
        provider_started_at_ms = now_ms()
        self._mcp_initialize()
        mcp_result = self._tools_call(session_id, arguments)
        audio_url = _extract_audio_url(self.config.base_url, mcp_result)
        audio_format = _audio_format(audio_url, self.config.default_format)
        audio = self._build_audio_ref(audio_url, audio_format, request_obj)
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
                model=self.model,
                voice_id=preset.voice_id if preset else None,
                request_id=session_id,
                raw={
                    "trace_id": request_obj.trace_id,
                    "queue_wait_ms": provider_started_at_ms - job.enqueued_at_ms,
                    "mcp_session_id": session_id,
                    "mcp_tool_name": self.config.mcp_tool_name,
                    "arguments": arguments,
                    "audio_url": audio_url,
                },
            ),
        )

    def _select_voice(self, request_obj: TtsRequest) -> VoxCpm2VoicePreset | None:
        voice_id = request_obj.voice.voice_id or self.config.default_voice_id
        if voice_id is None:
            return None
        preset = self.config.voices.get(voice_id)
        if preset is None:
            raise TtsInputError(TTS_INVALID_CONFIG, f"VoxCPM2 voice preset not found: {voice_id}", provider=self.provider)
        return preset

    def _build_arguments(self, request_obj: TtsRequest, preset: VoxCpm2VoicePreset | None) -> dict[str, Any]:
        reference = self._reference_wav_value(preset)
        prompt_text = request_obj.voice.prompt_text or (preset.prompt_text if preset else "") or ""
        control_instruction = request_obj.voice.voice_description or self.config.control_instruction
        return {
            "text_input": request_obj.text.strip(),
            "control_instruction": control_instruction,
            "reference_wav_path_input": reference,
            "use_prompt_text": self.config.use_prompt_text,
            "prompt_text_input": prompt_text,
            "cfg_value_input": float(self.config.cfg_value),
            "do_normalize": bool(self.config.do_normalize),
            "denoise": bool(self.config.denoise),
        }

    def _reference_wav_value(self, preset: VoxCpm2VoicePreset | None) -> str:
        if preset is None:
            return ""
        if preset.reference_wav_url:
            return preset.reference_wav_url
        assert preset.reference_wav_path is not None
        if not self.config.upload_files:
            return preset.reference_wav_path
        return self._upload_file(Path(preset.reference_wav_path))

    def _mcp_initialize(self) -> None:
        if self._mcp_initialized:
            return
        request_id = "init-" + uuid.uuid4().hex[:8]
        body = {
            "jsonrpc": "2.0",
            "id": request_id,
            "method": "initialize",
            "params": {
                "protocolVersion": "2024-11-05",
                "capabilities": {},
                "clientInfo": {"name": "pixel-soul-voxcpm2-client", "version": "1.0"},
            },
        }
        result = self._post_mcp(body, request_id, accept="application/json, text/event-stream")
        if not isinstance(result.get("protocolVersion"), str):
            raise TtsProviderError(TTS_PROVIDER_ERROR, f"VoxCPM2 MCP initialize unexpected response: {result!r}", provider=self.provider)
        self._mcp_initialized = True

    def _tools_call(self, session_id: str, arguments: dict[str, Any]) -> dict[str, Any]:
        body = {
            "jsonrpc": "2.0",
            "id": session_id,
            "method": "tools/call",
            "params": {"name": self.config.mcp_tool_name, "arguments": arguments},
        }
        result = self._post_mcp(body, session_id, accept="text/event-stream, application/json")
        if result.get("isError") is True:
            content = result.get("content")
            text = content[0].get("text", "") if isinstance(content, list) and content and isinstance(content[0], dict) else ""
            raise TtsProviderError(TTS_PROVIDER_ERROR, f"VoxCPM2 MCP tools/call error: {text}", provider=self.provider)
        return result

    def _post_mcp(self, body: dict[str, Any], expected_id: str, *, accept: str) -> dict[str, Any]:
        req = request.Request(
            self._mcp_url(),
            data=json.dumps(body, ensure_ascii=False).encode("utf-8"),
            headers=_headers(content_type="application/json", accept=accept),
            method="POST",
        )
        try:
            with request.urlopen(req, timeout=self.config.timeout_s) as resp:
                text = resp.read().decode("utf-8")
        except error.HTTPError as exc:
            message = exc.read().decode("utf-8", errors="replace")
            raise TtsProviderError(TTS_PROVIDER_ERROR, f"VoxCPM2 MCP request failed: {exc.code} {message}", provider=self.provider) from exc
        except OSError as exc:
            raise TtsProviderError(TTS_PROVIDER_ERROR, f"VoxCPM2 MCP request failed: {exc}", provider=self.provider) from exc
        return _parse_mcp_response(text, expected_id)

    def _upload_file(self, path: Path) -> str:
        data = path.read_bytes()
        self._validate_prompt_audio(path.name, data)
        boundary = "----WebKitFormBoundary" + uuid.uuid4().hex
        body = b"".join(
            [
                f"--{boundary}\r\n".encode(),
                f'Content-Disposition: form-data; name="files"; filename="{path.name}"\r\n'.encode(),
                f"Content-Type: {_mime_type(path)}\r\n\r\n".encode(),
                data,
                f"\r\n--{boundary}--\r\n".encode(),
            ]
        )
        req = request.Request(
            urljoin(self.config.base_url.rstrip("/") + "/", "gradio_api/upload"),
            data=body,
            headers=_headers(content_type=f"multipart/form-data; boundary={boundary}"),
            method="POST",
        )
        try:
            with request.urlopen(req, timeout=self.config.timeout_s) as resp:
                response = json.loads(resp.read().decode("utf-8"))
        except error.HTTPError as exc:
            message = exc.read().decode("utf-8", errors="replace")
            raise TtsProviderError(TTS_PROVIDER_ERROR, f"VoxCPM2 prompt upload failed: {exc.code} {message}", provider=self.provider) from exc
        except OSError as exc:
            raise TtsProviderError(TTS_PROVIDER_ERROR, f"VoxCPM2 prompt upload failed: {exc}", provider=self.provider) from exc
        if not isinstance(response, list) or not response or not isinstance(response[0], str):
            raise TtsProviderError(TTS_PROVIDER_ERROR, f"VoxCPM2 prompt upload unexpected response: {response!r}", provider=self.provider)
        return _gradio_file_url(self.config.base_url, response[0])

    def _validate_prompt_audio(self, filename: str, data: bytes) -> None:
        if self.config.min_prompt_sample_rate is None:
            return
        try:
            with wave.open(io.BytesIO(data), "rb") as audio:
                sample_rate = audio.getframerate()
        except wave.Error as exc:
            raise TtsInputError(TTS_INVALID_CONFIG, f"VoxCPM2 prompt audio must be WAV: {filename}", provider=self.provider) from exc
        if sample_rate < self.config.min_prompt_sample_rate:
            raise TtsInputError(
                TTS_INVALID_CONFIG,
                f"VoxCPM2 prompt audio sample rate {sample_rate} below {self.config.min_prompt_sample_rate}: {filename}",
                provider=self.provider,
            )

    def _build_audio_ref(self, audio_url: str, audio_format: str, request_obj: TtsRequest) -> TtsAudioRef:
        if request_obj.output.mode == "file":
            assert request_obj.output.output_dir is not None
            output_dir = Path(request_obj.output.output_dir)
            output_dir.mkdir(parents=True, exist_ok=True)
            suffix = "." + audio_format if audio_format else ".wav"
            output_path = output_dir / f"tts_{uuid.uuid4().hex}{suffix}"
            if audio_url.startswith(("http://", "https://")):
                output_path.write_bytes(self._download_audio(audio_url))
            else:
                shutil.copyfile(audio_url, output_path)
            return TtsAudioRef(path=str(output_path), format=audio_format, mime_type=_audio_mime_type(audio_format))

        if audio_url.startswith(("http://", "https://")):
            audio_bytes = self._download_audio(audio_url)
        else:
            audio_bytes = Path(audio_url).read_bytes()
        return TtsAudioRef(bytes_data=audio_bytes, format=audio_format, mime_type=_audio_mime_type(audio_format))

    def _download_audio(self, audio_url: str) -> bytes:
        try:
            with request.urlopen(audio_url, timeout=self.config.timeout_s) as resp:
                return resp.read()
        except error.HTTPError as exc:
            message = exc.read().decode("utf-8", errors="replace")
            raise TtsProviderError(TTS_PROVIDER_ERROR, f"VoxCPM2 audio download failed: {exc.code} {message}", provider=self.provider) from exc
        except OSError as exc:
            raise TtsProviderError(TTS_PROVIDER_ERROR, f"VoxCPM2 audio download failed: {exc}", provider=self.provider) from exc

    def _mcp_url(self) -> str:
        return self.config.base_url.rstrip("/") + "/gradio_api/mcp/"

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
                    job.future.set_exception(TtsProviderError(TTS_CLIENT_CLOSED, "voxcpm2 TTS client is closing", provider=self.provider))
            finally:
                self._queue.task_done()


def _parse_mcp_response(text: str, expected_id: str) -> dict[str, Any]:
    stripped = text.strip()
    if stripped.startswith("{"):
        parsed = json.loads(stripped)
        return _jsonrpc_result(parsed, expected_id)

    last_data: Any = None
    for line in text.splitlines():
        if not line.startswith("data: "):
            continue
        data_text = line.removeprefix("data: ").strip()
        if not data_text or data_text == "[DONE]":
            continue
        try:
            parsed = json.loads(data_text)
        except json.JSONDecodeError:
            continue
        if isinstance(parsed, dict) and parsed.get("id") == expected_id:
            return _jsonrpc_result(parsed, expected_id)
        last_data = parsed
    if isinstance(last_data, dict):
        return _jsonrpc_result(last_data, expected_id)
    raise TtsProviderError(TTS_PROVIDER_ERROR, f"VoxCPM2 MCP SSE stream returned no data for id={expected_id}: {text[:500]}", provider=VoxCpm2TtsClient.provider)


def _jsonrpc_result(parsed: dict[str, Any], expected_id: str) -> dict[str, Any]:
    if "result" in parsed and (parsed.get("id") in {expected_id, None} or "id" not in parsed):
        result = parsed["result"]
        if isinstance(result, dict):
            return result
    if "error" in parsed:
        raise TtsProviderError(TTS_PROVIDER_ERROR, f"VoxCPM2 MCP error: {parsed['error']}", provider=VoxCpm2TtsClient.provider)
    if "protocolVersion" in parsed or "content" in parsed:
        return parsed
    raise TtsProviderError(TTS_PROVIDER_ERROR, f"VoxCPM2 MCP unexpected response: {parsed!r}", provider=VoxCpm2TtsClient.provider)


def _extract_audio_url(base_url: str, mcp_result: dict[str, Any]) -> str:
    content = mcp_result.get("content")
    if not isinstance(content, list) or not content:
        raise TtsProviderError(TTS_OUTPUT_EMPTY, f"VoxCPM2 MCP result missing content: {mcp_result!r}", provider=VoxCpm2TtsClient.provider)
    for item in content:
        if not isinstance(item, dict):
            continue
        if item.get("type") == "text":
            text = str(item.get("text", "")).strip()
            if text.startswith(("http://", "https://")):
                return text
            if text.startswith("/"):
                return urljoin(base_url.rstrip("/") + "/", text.lstrip("/"))
            parsed = _try_parse_file_list(text)
            if parsed:
                return _normalize_audio_url(base_url, parsed)
        if item.get("type") == "resource":
            resource_obj = item.get("resource")
            uri = resource_obj.get("uri") if isinstance(resource_obj, dict) else None
            if isinstance(uri, str) and uri:
                return _normalize_audio_url(base_url, uri)
    raise TtsProviderError(TTS_OUTPUT_EMPTY, f"VoxCPM2 MCP result has no audio URL: {content!r}", provider=VoxCpm2TtsClient.provider)


def _try_parse_file_list(text: str) -> str | None:
    for parser in (json.loads, ast.literal_eval):
        try:
            parsed = parser(text)
        except (json.JSONDecodeError, ValueError, SyntaxError):
            continue
        if isinstance(parsed, list):
            for obj in parsed:
                if isinstance(obj, dict):
                    url = obj.get("url") or obj.get("path")
                    if isinstance(url, str):
                        return url
        if isinstance(parsed, dict):
            url = parsed.get("url") or parsed.get("path")
            if isinstance(url, str):
                return url
    return None


def _normalize_audio_url(base_url: str, value: str) -> str:
    if value.startswith(("http://", "https://")):
        return value
    return _gradio_file_url(base_url, value)


def _gradio_file_url(base_url: str, value: str) -> str:
    if value.startswith(("http://", "https://")):
        return value
    if value.startswith("/gradio_api/") or value.startswith("/file="):
        return urljoin(base_url.rstrip("/") + "/", value.lstrip("/"))
    if value.startswith("/"):
        return urljoin(base_url.rstrip("/") + "/", "gradio_api/file=" + quote(value, safe=""))
    return urljoin(base_url.rstrip("/") + "/", value)


def _audio_format(audio_url: str, default_format: str) -> str:
    suffix = Path(urlparse(audio_url).path).suffix.lstrip(".")
    return suffix or default_format or "wav"


def _headers(*, content_type: str | None = None, accept: str | None = None) -> dict[str, str]:
    headers = {"User-Agent": "Mozilla/5.0"}
    if content_type:
        headers["Content-Type"] = content_type
    if accept:
        headers["Accept"] = accept
    return headers


def _mime_type(path: Path) -> str:
    return mimetypes.guess_type(path.name)[0] or "application/octet-stream"


def _audio_mime_type(audio_format: str) -> str:
    return mimetypes.types_map.get("." + audio_format.lower(), "audio/wav")
