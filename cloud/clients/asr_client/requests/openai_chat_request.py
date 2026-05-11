from __future__ import annotations

import base64
import json
import mimetypes
from pathlib import Path
from typing import Any
from urllib import error, request

from clients.agent_client.resolver import ResourceEndpoint
from clients.env_config import config_env_path, resolve_env_value

from ..types import AsrTranscriptionResult


class OpenAiChatRequest:
    api_format = "openai_chat"

    def run(self, endpoint: ResourceEndpoint, payload: dict[str, Any]) -> AsrTranscriptionResult:
        api_key_env = str(endpoint.options.get("api_key_env", "DASHSCOPE_API_KEY"))
        api_key = resolve_env_value(api_key_env, _asr_env_path())
        if not api_key:
            raise RuntimeError("DASHSCOPE_API_KEY is required for OpenAI Chat ASR API")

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
            raise RuntimeError(f"OpenAI Chat ASR HTTP request failed: {exc.code} {message}") from exc

        return _to_result(response)


def _to_request_body(endpoint: ResourceEndpoint, payload: dict[str, Any]) -> dict[str, Any]:
    asr_options: dict[str, Any] = {"enable_itn": bool(endpoint.options.get("enable_itn", False))}
    language = payload.get("language")
    if isinstance(language, str) and language:
        asr_options["language"] = language

    return {
        "model": payload.get("model") or endpoint.model,
        "messages": [
            {
                "role": "user",
                "content": [
                    {
                        "type": "input_audio",
                        "input_audio": {"data": _audio_data(payload["audio_ref"])},
                    }
                ],
            }
        ],
        "stream": False,
        "asr_options": asr_options,
    }


def _audio_data(audio_ref: str) -> str:
    if audio_ref.startswith(("http://", "https://", "data:")):
        return audio_ref

    path_text = audio_ref.removeprefix("file://")
    path = Path(path_text)
    if not path.is_file():
        raise RuntimeError(f"ASR audio file not found: {audio_ref}")

    mime_type = mimetypes.guess_type(path.name)[0] or "application/octet-stream"
    data = base64.b64encode(path.read_bytes()).decode("ascii")
    return f"data:{mime_type};base64,{data}"


def _to_result(response: Any) -> AsrTranscriptionResult:
    if not isinstance(response, dict):
        return AsrTranscriptionResult("completed", str(response), None, None, [], None)

    if response.get("ok") is False:
        err = response.get("error")
        if isinstance(err, dict):
            message = err.get("message") or err.get("code") or "OpenAI Chat ASR request failed"
        else:
            message = "OpenAI Chat ASR request failed"
        raise RuntimeError(str(message))

    data = response.get("data") if isinstance(response.get("data"), dict) else response
    text = _extract_text(data)
    language = _extract_language(data)
    logs_ref = data.get("request_id") or data.get("id") or data.get("logs_ref")
    if not isinstance(logs_ref, str):
        logs_ref = None
    return AsrTranscriptionResult("completed", text, language, None, [], logs_ref)


def _asr_env_path() -> Path:
    return config_env_path("asr.env")


def _extract_text(data: dict[str, Any]) -> str:
    choices = data.get("choices")
    if isinstance(choices, list) and choices:
        message = choices[0].get("message") if isinstance(choices[0], dict) else None
        if isinstance(message, dict):
            content = message.get("content")
            if isinstance(content, str) and content:
                return content
            if isinstance(content, list):
                for item in content:
                    if isinstance(item, dict) and isinstance(item.get("text"), str):
                        return item["text"]

    output = data.get("output")
    if isinstance(output, dict):
        return _extract_text(output)

    for key in ("text", "transcript", "result", "sentence", "output"):
        value = data.get(key)
        if isinstance(value, str) and value:
            return value
    return json.dumps(data, ensure_ascii=False)


def _extract_language(data: dict[str, Any]) -> str | None:
    for key in ("language", "language_name"):
        value = data.get(key)
        if isinstance(value, str) and value:
            return value

    choices = data.get("choices")
    if isinstance(choices, list) and choices:
        message = choices[0].get("message") if isinstance(choices[0], dict) else None
        if isinstance(message, dict):
            annotations = message.get("annotations")
            if isinstance(annotations, list):
                for annotation in annotations:
                    if not isinstance(annotation, dict):
                        continue
                    for key in ("language", "language_name"):
                        value = annotation.get(key)
                        if isinstance(value, str) and value:
                            return value

    output = data.get("output")
    if isinstance(output, dict):
        return _extract_language(output)
    return None
