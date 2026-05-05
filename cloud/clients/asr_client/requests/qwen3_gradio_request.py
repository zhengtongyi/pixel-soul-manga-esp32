from __future__ import annotations

import json
import mimetypes
import uuid
from pathlib import Path
from typing import Any
from urllib import error, request
from urllib.parse import urljoin

from clients.agent_client.resolver import ResourceEndpoint

from ..types import AsrTranscriptionResult


class Qwen3GradioRequest:
    api_format = "qwen3_gradio"

    def run(self, endpoint: ResourceEndpoint, payload: dict[str, Any]) -> AsrTranscriptionResult:
        audio_path = _audio_path(payload["audio_ref"])
        timeout_ms = payload.get("timeout_ms") if isinstance(payload.get("timeout_ms"), int) else endpoint.timeout_ms
        session_hash = "asrtest" + uuid.uuid4().hex[:8]
        server_path = _upload(endpoint, audio_path, timeout_ms)
        response = _infer(endpoint, audio_path, server_path, payload, timeout_ms, session_hash)
        return _to_result(response, session_hash)


def _audio_path(audio_ref: str) -> Path:
    if audio_ref.startswith(("http://", "https://", "data:")):
        raise RuntimeError(f"Qwen3 Gradio ASR requires a local audio file: {audio_ref}")

    path = Path(audio_ref.removeprefix("file://"))
    if not path.is_file():
        raise RuntimeError(f"ASR audio file not found: {audio_ref}")
    return path


def _upload(endpoint: ResourceEndpoint, path: Path, timeout_ms: int) -> str:
    boundary = "----WebKitFormBoundary" + uuid.uuid4().hex
    body = bytearray()
    body.extend(f"--{boundary}\r\n".encode())
    body.extend(f"Content-Disposition: form-data; name=\"files\"; filename=\"{path.name}\"\r\n".encode())
    body.extend(f"Content-Type: {_mime_type(path)}\r\n\r\n".encode())
    body.extend(path.read_bytes())
    body.extend(f"\r\n--{boundary}--\r\n".encode())

    req = request.Request(
        _endpoint_url(endpoint, "upload_path", "/gradio_api/upload"),
        data=bytes(body),
        headers={"Content-Type": f"multipart/form-data; boundary={boundary}", "User-Agent": "Mozilla/5.0"},
        method="POST",
    )

    try:
        with request.urlopen(req, timeout=timeout_ms / 1000) as resp:
            response = json.loads(resp.read().decode("utf-8"))
    except error.HTTPError as exc:
        message = exc.read().decode("utf-8", errors="replace")
        raise RuntimeError(f"Qwen3 Gradio ASR upload failed: {exc.code} {message}") from exc

    if not isinstance(response, list) or not response or not isinstance(response[0], str):
        raise RuntimeError(f"Qwen3 Gradio ASR upload returned unexpected response: {response!r}")
    return response[0]


def _infer(
    endpoint: ResourceEndpoint,
    audio_path: Path,
    server_path: str,
    payload: dict[str, Any],
    timeout_ms: int,
    session_hash: str,
) -> dict[str, Any]:
    body = json.dumps(_to_request_body(endpoint, audio_path, server_path, payload, session_hash), ensure_ascii=False).encode("utf-8")
    req = request.Request(
        _endpoint_url(endpoint, "run_path", "/gradio_api/run/asr_inference"),
        data=body,
        headers={"Content-Type": "application/json", "User-Agent": "Mozilla/5.0"},
        method="POST",
    )

    try:
        with request.urlopen(req, timeout=timeout_ms / 1000) as resp:
            response = json.loads(resp.read().decode("utf-8"))
    except error.HTTPError as exc:
        message = exc.read().decode("utf-8", errors="replace")
        raise RuntimeError(f"Qwen3 Gradio ASR inference failed: {exc.code} {message}") from exc

    if not isinstance(response, dict):
        raise RuntimeError(f"Qwen3 Gradio ASR inference returned unexpected response: {response!r}")
    return response


def _to_request_body(
    endpoint: ResourceEndpoint,
    audio_path: Path,
    server_path: str,
    payload: dict[str, Any],
    session_hash: str,
) -> dict[str, Any]:
    language = payload.get("language")
    if not isinstance(language, str) or not language:
        language = endpoint.options.get("default_language")
    if not isinstance(language, str) or not language:
        language = "auto"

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


def _to_result(response: dict[str, Any], session_hash: str) -> AsrTranscriptionResult:
    data = response.get("data")
    if not isinstance(data, list) or not data:
        raise RuntimeError(f"Qwen3 Gradio ASR inference response missing data: {response!r}")

    text = data[0] if isinstance(data[0], str) else json.dumps(data[0], ensure_ascii=False)
    language = data[1] if len(data) > 1 and isinstance(data[1], str) else None
    duration = response.get("duration")
    duration_ms = int(duration * 1000) if isinstance(duration, (int, float)) else None
    return AsrTranscriptionResult("completed", text, language, duration_ms, [], f"qwen3-gradio:{session_hash}")


def _endpoint_url(endpoint: ResourceEndpoint, option_name: str, default_path: str) -> str:
    path = endpoint.options.get(option_name)
    if not isinstance(path, str) or not path:
        path = default_path
    return urljoin(endpoint.url.rstrip("/") + "/", path.lstrip("/"))


def _mime_type(path: Path) -> str:
    return mimetypes.guess_type(path.name)[0] or "application/octet-stream"
