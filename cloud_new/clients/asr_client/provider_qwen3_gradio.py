from __future__ import annotations

import asyncio
import json
import mimetypes
import uuid
from dataclasses import dataclass
from pathlib import Path
from typing import Any
from urllib import error, request
from urllib.parse import urljoin

from .errors import (
    ASR_INPUT_EMPTY,
    ASR_PARSE_ERROR,
    ASR_PROVIDER_ERROR,
    ASR_PROVIDER_TIMEOUT,
    AsrInputError,
    AsrProviderError,
    AsrTimeoutError,
)
from .audio_input import materialize_wav_file
from .time_utils import now_ms
from .types import AsrProviderInfo, AsrRequest, AsrResult, AsrTiming


@dataclass(frozen=True)
class Qwen3GradioAsrConfig:
    url: str | None = None
    timeout_ms: int = 15_000
    model: str = "qwen3-asr-demo"
    upload_path: str = "/gradio_api/upload"
    run_path: str = "/gradio_api/run/asr_inference"
    default_language: str = "auto"


class Qwen3GradioAsrClient:
    provider = "qwen3_gradio"

    def __init__(self, config: Qwen3GradioAsrConfig | None = None) -> None:
        self.config = config or Qwen3GradioAsrConfig()
        if not self.config.url:
            raise AsrInputError(
                ASR_INPUT_EMPTY,
                "qwen3_gradio url must be configured explicitly",
                provider=self.provider,
            )

    async def transcribe(self, request: AsrRequest) -> AsrResult:
        try:
            return await asyncio.to_thread(self._transcribe_sync, request)
        except asyncio.CancelledError:
            raise

    def _transcribe_sync(self, request: AsrRequest) -> AsrResult:
        started_at_ms = now_ms()
        session_hash = "asrtest" + uuid.uuid4().hex[:8]

        with materialize_wav_file(request, provider=self.provider) as audio_path:
            server_path = self._upload(audio_path)
            response = self._infer(audio_path, server_path, request, session_hash)

        ended_at_ms = now_ms()
        text, language, provider_latency_ms = _parse_response(response)
        return AsrResult(
            transcript=text,
            segments=[],
            confidence=None,
            timing=AsrTiming(
                started_at_ms=started_at_ms,
                ended_at_ms=ended_at_ms,
                latency_ms=ended_at_ms - started_at_ms,
                provider_latency_ms=provider_latency_ms,
            ),
            provider_info=AsrProviderInfo(
                provider=self.provider,
                model=self.config.model,
                request_id=session_hash,
                raw={
                    "language": language,
                    "response": response,
                    "trace_id": request.trace_id,
                },
            ),
        )

    def _upload(self, path: Path) -> str:
        boundary = "----WebKitFormBoundary" + uuid.uuid4().hex
        body = bytearray()
        body.extend(f"--{boundary}\r\n".encode())
        body.extend(f"Content-Disposition: form-data; name=\"files\"; filename=\"{path.name}\"\r\n".encode())
        body.extend(f"Content-Type: {_mime_type(path)}\r\n\r\n".encode())
        body.extend(path.read_bytes())
        body.extend(f"\r\n--{boundary}--\r\n".encode())

        req = request.Request(
            self._endpoint_url(self.config.upload_path),
            data=bytes(body),
            headers={
                "Content-Type": f"multipart/form-data; boundary={boundary}",
                "User-Agent": "Mozilla/5.0",
            },
            method="POST",
        )
        response = self._read_json(req, phase="upload")
        if not isinstance(response, list) or not response or not isinstance(response[0], str):
            raise AsrProviderError(
                ASR_PARSE_ERROR,
                f"Qwen3 Gradio ASR upload returned unexpected response: {response!r}",
                provider=self.provider,
                raw=response,
            )
        return response[0]

    def _infer(
        self,
        audio_path: Path,
        server_path: str,
        request_data: AsrRequest,
        session_hash: str,
    ) -> dict[str, Any]:
        body = json.dumps(
            self._to_request_body(audio_path, server_path, request_data, session_hash),
            ensure_ascii=False,
        ).encode("utf-8")
        req = request.Request(
            self._endpoint_url(self.config.run_path),
            data=body,
            headers={"Content-Type": "application/json", "User-Agent": "Mozilla/5.0"},
            method="POST",
        )
        response = self._read_json(req, phase="inference")
        if not isinstance(response, dict):
            raise AsrProviderError(
                ASR_PARSE_ERROR,
                f"Qwen3 Gradio ASR inference returned unexpected response: {response!r}",
                provider=self.provider,
                raw=response,
            )
        return response

    def _to_request_body(
        self,
        audio_path: Path,
        server_path: str,
        request_data: AsrRequest,
        session_hash: str,
    ) -> dict[str, Any]:
        language = _provider_language(request_data.metadata.language, self.config.default_language)
        filedata = {
            "path": server_path,
            "orig_name": audio_path.name,
            "mime_type": _mime_type(audio_path),
            "meta": {"_type": "gradio.FileData"},
        }
        return {
            "data": [filedata, "", language, False],
            "event_data": None,
            "dataType": ["file", "textbox", "dropdown", "checkbox"],
            "session_hash": session_hash,
        }

    def _read_json(self, req: request.Request, *, phase: str) -> Any:
        try:
            with request.urlopen(req, timeout=self.config.timeout_ms / 1000) as resp:
                return json.loads(resp.read().decode("utf-8"))
        except TimeoutError as exc:
            raise AsrTimeoutError(
                ASR_PROVIDER_TIMEOUT,
                f"Qwen3 Gradio ASR {phase} timed out",
                provider=self.provider,
            ) from exc
        except error.HTTPError as exc:
            message_preview = exc.read().decode("utf-8", errors="replace")[:1000]
            raise AsrProviderError(
                ASR_PROVIDER_ERROR,
                f"Qwen3 Gradio ASR {phase} failed: {exc.code} {message_preview}",
                provider=self.provider,
                raw={"status": exc.code, "body": message_preview},
            ) from exc
        except error.URLError as exc:
            reason = str(exc.reason)
            if isinstance(exc.reason, TimeoutError) or "timed out" in reason.lower() or "timeout" in reason.lower():
                raise AsrTimeoutError(
                    ASR_PROVIDER_TIMEOUT,
                    f"Qwen3 Gradio ASR {phase} timed out: {reason}",
                    provider=self.provider,
                    raw={"reason": reason},
                ) from exc
            raise AsrProviderError(
                ASR_PROVIDER_ERROR,
                f"Qwen3 Gradio ASR {phase} failed: {reason}",
                provider=self.provider,
                raw={"reason": reason},
            ) from exc
        except json.JSONDecodeError as exc:
            raise AsrProviderError(
                ASR_PARSE_ERROR,
                f"Qwen3 Gradio ASR {phase} response is not JSON",
                provider=self.provider,
            ) from exc

    def _endpoint_url(self, path: str) -> str:
        return urljoin(self.config.url.rstrip("/") + "/", path.lstrip("/"))


def _parse_response(response: dict[str, Any]) -> tuple[str, str | None, int | None]:
    data = response.get("data")
    if not isinstance(data, list) or not data:
        raise AsrProviderError(
            ASR_PARSE_ERROR,
            f"Qwen3 Gradio ASR inference response missing data: {response!r}",
            provider=Qwen3GradioAsrClient.provider,
            raw=response,
        )

    if not isinstance(data[0], str):
        raise AsrProviderError(
            ASR_PARSE_ERROR,
            f"Qwen3 Gradio ASR transcript must be a string: {data[0]!r}",
            provider=Qwen3GradioAsrClient.provider,
            raw=response,
        )
    text = data[0]
    language = data[1] if len(data) > 1 and isinstance(data[1], str) else None
    duration = response.get("duration")
    provider_latency_ms = int(duration * 1000) if isinstance(duration, (int, float)) else None
    return text, language, provider_latency_ms


def _provider_language(language: str | None, default_language: str) -> str:
    if not language:
        return default_language
    normalized = language.strip()
    # Qwen3 Gradio demo expects its dropdown labels, not BCP-47 tags.
    # Use provider default "auto" for zh-CN unless explicitly overridden.
    if normalized in {"zh-CN", "zh_CN"}:
        return default_language
    return normalized


def _mime_type(path: Path) -> str:
    return mimetypes.guess_type(path.name)[0] or "application/octet-stream"
