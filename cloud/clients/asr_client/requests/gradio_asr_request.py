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


class GradioAsrRequest:
    api_format = "gradio_asr"

    def run(self, endpoint: ResourceEndpoint, payload: dict[str, Any]) -> AsrTranscriptionResult:
        audio_path = _audio_path(payload["audio_ref"])
        timeout_ms = payload.get("timeout_ms") if isinstance(payload.get("timeout_ms"), int) else endpoint.timeout_ms
        session_hash = "asr" + uuid.uuid4().hex[:12]
        server_path = _upload(endpoint, audio_path, timeout_ms)
        response = _infer(endpoint, audio_path, server_path, payload, timeout_ms, session_hash)
        return _to_result(endpoint, response, session_hash)


def _audio_path(audio_ref: str) -> Path:
    if audio_ref.startswith(("http://", "https://", "data:")):
        raise RuntimeError(f"Gradio ASR requires a local audio file: {audio_ref}")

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
        raise RuntimeError(f"Gradio ASR upload failed: {exc.code} {message}") from exc

    if not isinstance(response, list) or not response or not isinstance(response[0], str):
        raise RuntimeError(f"Gradio ASR upload returned unexpected response: {response!r}")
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
        raise RuntimeError(f"Gradio ASR inference failed: {exc.code} {message}") from exc

    if not isinstance(response, dict):
        raise RuntimeError(f"Gradio ASR inference returned unexpected response: {response!r}")
    return response


def _to_request_body(
    endpoint: ResourceEndpoint,
    audio_path: Path,
    server_path: str,
    payload: dict[str, Any],
    session_hash: str,
) -> dict[str, Any]:
    filedata = {
        "path": server_path,
        "orig_name": audio_path.name,
        "mime_type": _mime_type(audio_path),
        "meta": {"_type": "gradio.FileData"},
    }
    specs = endpoint.options.get("data_spec")
    if not isinstance(specs, list) or not specs:
        specs = [{"kind": "file"}]

    data = [_resolve_value(spec, filedata, endpoint, payload) for spec in specs]
    data_type = endpoint.options.get("data_type")
    if not isinstance(data_type, list) or len(data_type) != len(data):
        data_type = ["file" if item is filedata else "textbox" for item in data]

    return {
        "data": data,
        "event_data": None,
        "dataType": data_type,
        "session_hash": session_hash,
    }


def _resolve_value(spec: Any, filedata: dict[str, Any], endpoint: ResourceEndpoint, payload: dict[str, Any]) -> Any:
    if not isinstance(spec, dict):
        return spec

    kind = spec.get("kind")
    if kind == "file":
        return filedata
    if kind == "model":
        return payload.get("model") or endpoint.model or spec.get("default", "")
    if kind == "language":
        return payload.get("language") or endpoint.options.get("default_language") or spec.get("default", "")
    if kind == "metadata":
        metadata = payload.get("metadata") if isinstance(payload.get("metadata"), dict) else {}
        key = spec.get("key")
        if isinstance(key, str) and key in metadata:
            return metadata[key]
        return spec.get("default", "")
    if kind == "option":
        key = spec.get("key")
        if isinstance(key, str):
            return endpoint.options.get(key, spec.get("default", ""))
    return spec.get("default", "")


def _to_result(endpoint: ResourceEndpoint, response: dict[str, Any], session_hash: str) -> AsrTranscriptionResult:
    data = response.get("data")
    if not isinstance(data, list) or not data:
        raise RuntimeError(f"Gradio ASR inference response missing data: {response!r}")

    text_index = _int_option(endpoint, "text_index", 0)
    language_index = _optional_int_option(endpoint, "language_index")
    timestamp_index = _optional_int_option(endpoint, "timestamp_index")

    text_value = data[text_index] if text_index < len(data) else data[0]
    text = text_value if isinstance(text_value, str) else json.dumps(text_value, ensure_ascii=False)
    language = data[language_index] if language_index is not None and language_index < len(data) and isinstance(data[language_index], str) else None
    duration = response.get("duration")
    duration_ms = int(duration * 1000) if isinstance(duration, (int, float)) else None
    segments = _segments(data, timestamp_index)
    return AsrTranscriptionResult("completed", text, language, duration_ms, segments, f"gradio-asr:{session_hash}")


def _segments(data: list[Any], timestamp_index: int | None) -> list[Any]:
    if timestamp_index is None or timestamp_index >= len(data):
        return []

    timestamps = data[timestamp_index]
    if isinstance(timestamps, list):
        return timestamps
    if isinstance(timestamps, str) and timestamps:
        try:
            parsed = json.loads(timestamps)
        except json.JSONDecodeError:
            return [{"timestamps": timestamps}]
        return parsed if isinstance(parsed, list) else [{"timestamps": parsed}]
    return []


def _endpoint_url(endpoint: ResourceEndpoint, option_name: str, default_path: str) -> str:
    path = endpoint.options.get(option_name)
    if not isinstance(path, str) or not path:
        path = default_path
    return urljoin(endpoint.url.rstrip("/") + "/", path.lstrip("/"))


def _int_option(endpoint: ResourceEndpoint, option_name: str, default: int) -> int:
    value = endpoint.options.get(option_name)
    return value if isinstance(value, int) and value >= 0 else default


def _optional_int_option(endpoint: ResourceEndpoint, option_name: str) -> int | None:
    value = endpoint.options.get(option_name)
    return value if isinstance(value, int) and value >= 0 else None


def _mime_type(path: Path) -> str:
    return mimetypes.guess_type(path.name)[0] or "application/octet-stream"
