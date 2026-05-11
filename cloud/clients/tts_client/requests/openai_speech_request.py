from __future__ import annotations

import json
import tempfile
import uuid
from pathlib import Path
from typing import Any
from urllib import error, request

from clients.agent_client.resolver import ResourceEndpoint
from clients.env_config import config_env_path, resolve_env_value

from ..types import TtsSynthesisResult


class OpenAiSpeechRequest:
    api_format = "openai_speech"

    def run(self, endpoint: ResourceEndpoint, payload: dict[str, Any]) -> TtsSynthesisResult:
        api_key_env = str(endpoint.options.get("api_key_env", "DASHSCOPE_API_KEY"))
        api_key = resolve_env_value(api_key_env, _tts_env_path())
        if not api_key:
            raise RuntimeError("DASHSCOPE_API_KEY is required for OpenAI Speech TTS API")

        body = json.dumps(_to_request_body(endpoint, payload), ensure_ascii=False).encode("utf-8")
        req = request.Request(
            endpoint.url,
            data=body,
            headers={
                "Authorization": f"Bearer {api_key}",
                "Content-Type": "application/json",
            },
            method="POST",
        )

        try:
            timeout_ms = payload.get("timeout_ms") if isinstance(payload.get("timeout_ms"), int) else endpoint.timeout_ms
            with request.urlopen(req, timeout=timeout_ms / 1000) as resp:
                raw = resp.read()
                content_type = resp.headers.get("Content-Type", "")
        except error.HTTPError as exc:
            message = exc.read().decode("utf-8", errors="replace")
            raise RuntimeError(f"OpenAI Speech TTS HTTP request failed: {exc.code} {message}") from exc

        if "application/json" in content_type:
            return _to_json_result(json.loads(raw.decode("utf-8")), payload)
        return _to_binary_result(endpoint, raw, payload)


def _to_request_body(endpoint: ResourceEndpoint, payload: dict[str, Any]) -> dict[str, Any]:
    return {
        "model": payload.get("model") or endpoint.model,
        "input": payload["text"],
        "voice": payload.get("voice") or endpoint.options.get("default_voice", "default"),
        "response_format": payload.get("format") or endpoint.options.get("default_format", "mp3"),
    }


def _to_json_result(response: Any, payload: dict[str, Any]) -> TtsSynthesisResult:
    if not isinstance(response, dict):
        raise RuntimeError(f"OpenAI Speech TTS JSON response must be object: {response!r}")
    if response.get("ok") is False:
        err = response.get("error")
        message = err.get("message") if isinstance(err, dict) else "OpenAI Speech TTS request failed"
        raise RuntimeError(str(message))

    data = response.get("data") if isinstance(response.get("data"), dict) else response
    audio_url = data.get("audio_url") or data.get("url") or data.get("file") or data.get("ref")
    if not isinstance(audio_url, str) or not audio_url:
        raise RuntimeError(f"OpenAI Speech TTS JSON response missing audio_url: {response!r}")
    audio_format = data.get("format") if isinstance(data.get("format"), str) else payload.get("format", "mp3")
    duration_ms = data.get("duration_ms") if isinstance(data.get("duration_ms"), int) else None
    logs_ref = data.get("logs_ref") or data.get("request_id") or data.get("id")
    if not isinstance(logs_ref, str):
        logs_ref = None
    status = data.get("status") if isinstance(data.get("status"), str) else "completed"
    return TtsSynthesisResult(status, audio_url, str(audio_format), duration_ms, logs_ref)


def _to_binary_result(endpoint: ResourceEndpoint, audio_bytes: bytes, payload: dict[str, Any]) -> TtsSynthesisResult:
    audio_format = payload.get("format") if isinstance(payload.get("format"), str) else "mp3"
    output_dir = endpoint.options.get("output_dir")
    if not isinstance(output_dir, str) or not output_dir:
        output_dir = str(Path(tempfile.gettempdir()) / "pixel-soul-tts")
    path = Path(output_dir).expanduser().resolve()
    path.mkdir(parents=True, exist_ok=True)
    audio_path = path / f"tts-{uuid.uuid4().hex}.{audio_format}"
    audio_path.write_bytes(audio_bytes)
    return TtsSynthesisResult("completed", audio_path.as_uri(), audio_format, None, f"openai-speech:{endpoint.resource_id}")


def _tts_env_path() -> Path:
    return config_env_path("tts.env")
