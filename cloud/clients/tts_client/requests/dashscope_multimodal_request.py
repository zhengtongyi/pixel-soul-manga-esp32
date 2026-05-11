from __future__ import annotations

import base64
import json
import tempfile
import uuid
from pathlib import Path
from typing import Any
from urllib import error, request

from clients.agent_client.resolver import ResourceEndpoint
from clients.env_config import config_env_path, resolve_env_value

from ..types import TtsSynthesisResult


class DashScopeMultimodalRequest:
    api_format = "dashscope_multimodal"

    def run(self, endpoint: ResourceEndpoint, payload: dict[str, Any]) -> TtsSynthesisResult:
        api_key_env = str(endpoint.options.get("api_key_env", "DASHSCOPE_API_KEY"))
        api_key = resolve_env_value(api_key_env, _tts_env_path())
        if not api_key:
            raise RuntimeError("DASHSCOPE_API_KEY is required for DashScope TTS API")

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
                response = json.loads(resp.read().decode("utf-8"))
        except error.HTTPError as exc:
            message = exc.read().decode("utf-8", errors="replace")
            raise RuntimeError(f"DashScope TTS HTTP request failed: {exc.code} {message}") from exc

        return _to_result(endpoint, response, payload)


def _to_request_body(endpoint: ResourceEndpoint, payload: dict[str, Any]) -> dict[str, Any]:
    voice = payload.get("voice") or endpoint.options.get("default_voice")
    if endpoint.options.get("requires_custom_voice") is True and not voice:
        raise RuntimeError(f"DashScope TTS resource requires a custom voice: {endpoint.resource_id}")
    if not voice:
        voice = "Cherry"

    input_data: dict[str, Any] = {
        "text": payload["text"],
        "voice": voice,
        "language_type": _metadata_value(payload, "language_type") or endpoint.options.get("language_type", "Auto"),
    }
    instructions = _metadata_value(payload, "instructions") or endpoint.options.get("instructions")
    if isinstance(instructions, str) and instructions:
        input_data["instructions"] = instructions
    optimize = _metadata_value(payload, "optimize_instructions")
    if isinstance(optimize, bool):
        input_data["optimize_instructions"] = optimize
    elif isinstance(endpoint.options.get("optimize_instructions"), bool):
        input_data["optimize_instructions"] = endpoint.options["optimize_instructions"]

    return {
        "model": payload.get("model") or endpoint.model,
        "input": input_data,
    }


def _metadata_value(payload: dict[str, Any], key: str) -> Any:
    metadata = payload.get("metadata")
    if isinstance(metadata, dict):
        return metadata.get(key)
    return None


def _to_result(endpoint: ResourceEndpoint, response: Any, payload: dict[str, Any]) -> TtsSynthesisResult:
    if not isinstance(response, dict):
        raise RuntimeError(f"DashScope TTS response must be JSON object: {response!r}")
    status_code = response.get("status_code")
    if isinstance(status_code, int) and status_code >= 400:
        message = response.get("message") or response.get("code") or "DashScope TTS request failed"
        raise RuntimeError(str(message))

    output = response.get("output") if isinstance(response.get("output"), dict) else {}
    audio = output.get("audio") if isinstance(output.get("audio"), dict) else {}
    audio_url = audio.get("url")
    audio_format = payload.get("format") if isinstance(payload.get("format"), str) else endpoint.options.get("default_format", "mp3")
    if isinstance(audio_url, str) and audio_url:
        return TtsSynthesisResult("completed", audio_url, str(audio_format), None, _logs_ref(response))

    audio_data = audio.get("data")
    if isinstance(audio_data, str) and audio_data:
        return TtsSynthesisResult("completed", _write_audio(endpoint, audio_data, str(audio_format)), str(audio_format), None, _logs_ref(response))

    raise RuntimeError(f"DashScope TTS response missing output.audio.url/data: {response!r}")


def _write_audio(endpoint: ResourceEndpoint, audio_data: str, audio_format: str) -> str:
    output_dir = endpoint.options.get("output_dir")
    if not isinstance(output_dir, str) or not output_dir:
        output_dir = str(Path(tempfile.gettempdir()) / "pixel-soul-tts")
    path = Path(output_dir).expanduser().resolve()
    path.mkdir(parents=True, exist_ok=True)
    audio_path = path / f"tts-{uuid.uuid4().hex}.{audio_format}"
    audio_path.write_bytes(base64.b64decode(audio_data))
    return audio_path.as_uri()


def _logs_ref(response: dict[str, Any]) -> str | None:
    request_id = response.get("request_id")
    return request_id if isinstance(request_id, str) else None


def _tts_env_path() -> Path:
    return config_env_path("tts.env")
