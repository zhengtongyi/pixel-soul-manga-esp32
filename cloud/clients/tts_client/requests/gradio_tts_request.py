from __future__ import annotations

import io
import json
import mimetypes
import uuid
import wave
from pathlib import Path
from typing import Any
from urllib import error, request
from urllib.parse import quote, urljoin, urlparse

from clients.agent_client.resolver import ResourceEndpoint
from clients.env_config import config_env_path, resolve_env_value

from ..types import TtsSynthesisResult


class GradioTtsRequest:
    api_format = "gradio_tts"

    def run(self, endpoint: ResourceEndpoint, payload: dict[str, Any]) -> TtsSynthesisResult:
        timeout_ms = payload.get("timeout_ms") if isinstance(payload.get("timeout_ms"), int) else endpoint.timeout_ms
        session_hash = "tts" + uuid.uuid4().hex[:12]
        if isinstance(endpoint.options.get("call_path"), str):
            response = _call(endpoint, payload, timeout_ms, session_hash)
        else:
            response = _infer(endpoint, payload, timeout_ms, session_hash)
        return _to_result(endpoint, response, payload, session_hash)


def _headers(endpoint: ResourceEndpoint, *, content_type: str | None = None, accept: str | None = None) -> dict[str, str]:
    headers = {"User-Agent": "Mozilla/5.0"}
    if content_type:
        headers["Content-Type"] = content_type
    if accept:
        headers["Accept"] = accept
    cookie_env = endpoint.options.get("cookie_env")
    if isinstance(cookie_env, str):
        cookie = resolve_env_value(cookie_env, _tts_env_path())
        if cookie:
            headers["Cookie"] = cookie
    return headers


def _infer(endpoint: ResourceEndpoint, payload: dict[str, Any], timeout_ms: int, session_hash: str) -> dict[str, Any]:
    body = json.dumps(_to_request_body(endpoint, payload, timeout_ms, session_hash), ensure_ascii=False).encode("utf-8")
    req = request.Request(
        _endpoint_url(endpoint, "run_path", "/gradio_api/run/generate_audio"),
        data=body,
        headers=_headers(endpoint, content_type="application/json"),
        method="POST",
    )

    try:
        with request.urlopen(req, timeout=timeout_ms / 1000) as resp:
            response = json.loads(resp.read().decode("utf-8"))
    except error.HTTPError as exc:
        message = exc.read().decode("utf-8", errors="replace")
        raise RuntimeError(f"Gradio TTS inference failed: {exc.code} {message}") from exc

    if not isinstance(response, dict):
        raise RuntimeError(f"Gradio TTS inference returned unexpected response: {response!r}")
    return response


def _call(endpoint: ResourceEndpoint, payload: dict[str, Any], timeout_ms: int, session_hash: str) -> dict[str, Any]:
    body = json.dumps(_to_request_body(endpoint, payload, timeout_ms, session_hash), ensure_ascii=False).encode("utf-8")
    call_url = _endpoint_url(endpoint, "call_path", "/gradio_api/call/generate_audio")
    req = request.Request(
        call_url,
        data=body,
        headers=_headers(endpoint, content_type="application/json"),
        method="POST",
    )

    try:
        with request.urlopen(req, timeout=timeout_ms / 1000) as resp:
            started = json.loads(resp.read().decode("utf-8"))
    except error.HTTPError as exc:
        message = exc.read().decode("utf-8", errors="replace")
        raise RuntimeError(f"Gradio TTS call failed: {exc.code} {message}") from exc

    event_id = started.get("event_id") if isinstance(started, dict) else None
    if not isinstance(event_id, str) or not event_id:
        raise RuntimeError(f"Gradio TTS call returned no event_id: {started!r}")

    req = request.Request(
        call_url.rstrip("/") + "/" + event_id,
        headers=_headers(endpoint, accept="text/event-stream"),
        method="GET",
    )
    try:
        with request.urlopen(req, timeout=timeout_ms / 1000) as resp:
            return _parse_sse_response(resp.read().decode("utf-8"))
    except error.HTTPError as exc:
        message = exc.read().decode("utf-8", errors="replace")
        raise RuntimeError(f"Gradio TTS event stream failed: {exc.code} {message}") from exc


def _parse_sse_response(text: str) -> dict[str, Any]:
    last_data: Any = None
    for line in text.splitlines():
        if not line.startswith("data: "):
            continue
        data_text = line.removeprefix("data: ").strip()
        if not data_text or data_text == "[DONE]":
            continue
        parsed = json.loads(data_text)
        if isinstance(parsed, dict) and parsed.get("msg") == "process_completed" and isinstance(parsed.get("output"), dict):
            return parsed["output"]
        last_data = parsed
    if isinstance(last_data, dict) and isinstance(last_data.get("data"), list):
        return last_data
    if isinstance(last_data, list):
        return {"data": last_data}
    raise RuntimeError(f"Gradio TTS event stream returned no data: {text[:500]}")


def _to_request_body(endpoint: ResourceEndpoint, payload: dict[str, Any], timeout_ms: int, session_hash: str) -> dict[str, Any]:
    specs = endpoint.options.get("data_spec")
    if not isinstance(specs, list) or not specs:
        specs = [{"kind": "text"}]

    data = [_resolve_value(spec, endpoint, payload, timeout_ms) for spec in specs]
    data_type = endpoint.options.get("data_type")
    if not isinstance(data_type, list) or len(data_type) != len(data):
        data_type = ["audio" if _is_filedata(item) else "textbox" for item in data]

    return {
        "data": data,
        "event_data": None,
        "dataType": data_type,
        "session_hash": session_hash,
    }


def _resolve_value(spec: Any, endpoint: ResourceEndpoint, payload: dict[str, Any], timeout_ms: int) -> Any:
    if not isinstance(spec, dict):
        return spec

    kind = spec.get("kind")
    if kind == "text":
        return payload["text"]
    if kind == "voice":
        return payload.get("voice") or endpoint.options.get("default_voice") or spec.get("default", "")
    if kind == "format":
        return payload.get("format") or endpoint.options.get("default_format") or spec.get("default", "mp3")
    if kind == "model":
        return payload.get("model") or endpoint.model or spec.get("default", "")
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
    if kind == "file":
        source = _file_source(spec, payload)
        if not source:
            if spec.get("required") is True:
                key = spec.get("key") or "file"
                raise RuntimeError(f"Gradio TTS resource requires metadata file: {key}")
            return None
        return _filedata(endpoint, str(source), timeout_ms)
    return spec.get("default", "")


def _file_source(spec: dict[str, Any], payload: dict[str, Any]) -> Any:
    metadata = payload.get("metadata") if isinstance(payload.get("metadata"), dict) else {}
    key = spec.get("key")
    if isinstance(key, str) and key in metadata:
        return metadata[key]
    return spec.get("default")


def _filedata(endpoint: ResourceEndpoint, source: str, timeout_ms: int) -> dict[str, Any]:
    if source.startswith(("http://", "https://")):
        parsed = urlparse(source)
        name = Path(parsed.path).name or "prompt.wav"
        mime_type = mimetypes.guess_type(name)[0] or "audio/wav"
        if endpoint.options.get("upload_files") is False:
            return {
                "path": source,
                "url": source,
                "orig_name": name,
                "mime_type": mime_type,
                "meta": {"_type": "gradio.FileData"},
            }
        with request.urlopen(source, timeout=timeout_ms / 1000) as resp:
            data = resp.read()
        _validate_prompt_audio(endpoint, name, data)
        return _upload(endpoint, name, data, mime_type, timeout_ms)

    path = Path(source.removeprefix("file://"))
    if not path.is_file():
        raise RuntimeError(f"Gradio TTS prompt audio file not found: {source}")
    data = path.read_bytes()
    _validate_prompt_audio(endpoint, path.name, data)
    return _upload(endpoint, path.name, data, _mime_type(path), timeout_ms)


def _validate_prompt_audio(endpoint: ResourceEndpoint, filename: str, data: bytes) -> None:
    min_rate = endpoint.options.get("min_prompt_sample_rate")
    if not isinstance(min_rate, int):
        return
    try:
        with wave.open(io.BytesIO(data), "rb") as audio:
            sample_rate = audio.getframerate()
    except wave.Error as exc:
        raise RuntimeError(f"Gradio TTS prompt audio must be WAV for sample-rate validation: {filename}") from exc
    if sample_rate < min_rate:
        raise RuntimeError(f"Gradio TTS prompt audio sample rate {sample_rate} is below required {min_rate}: {filename}")


def _upload(endpoint: ResourceEndpoint, filename: str, data: bytes, mime_type: str, timeout_ms: int) -> dict[str, Any]:
    boundary = "----WebKitFormBoundary" + uuid.uuid4().hex
    body = bytearray()
    body.extend(f"--{boundary}\r\n".encode())
    body.extend(f"Content-Disposition: form-data; name=\"files\"; filename=\"{filename}\"\r\n".encode())
    body.extend(f"Content-Type: {mime_type}\r\n\r\n".encode())
    body.extend(data)
    body.extend(f"\r\n--{boundary}--\r\n".encode())

    req = request.Request(
        _endpoint_url(endpoint, "upload_path", "/gradio_api/upload"),
        data=bytes(body),
        headers=_headers(endpoint, content_type=f"multipart/form-data; boundary={boundary}"),
        method="POST",
    )

    try:
        with request.urlopen(req, timeout=timeout_ms / 1000) as resp:
            response = json.loads(resp.read().decode("utf-8"))
    except error.HTTPError as exc:
        message = exc.read().decode("utf-8", errors="replace")
        raise RuntimeError(f"Gradio TTS upload failed: {exc.code} {message}") from exc

    if not isinstance(response, list) or not response or not isinstance(response[0], str):
        raise RuntimeError(f"Gradio TTS upload returned unexpected response: {response!r}")
    return {
        "path": response[0],
        "orig_name": filename,
        "mime_type": mime_type,
        "meta": {"_type": "gradio.FileData"},
    }


def _to_result(endpoint: ResourceEndpoint, response: dict[str, Any], payload: dict[str, Any], session_hash: str) -> TtsSynthesisResult:
    data = response.get("data")
    if not isinstance(data, list) or not data:
        raise RuntimeError(f"Gradio TTS inference response missing data: {response!r}")

    output_index = _int_option(endpoint, "output_index", 0)
    audio_value = data[output_index] if output_index < len(data) else data[0]
    audio_url = _audio_url(endpoint, audio_value)
    audio_format = _audio_format(audio_url, payload, endpoint)
    duration = response.get("duration")
    duration_ms = int(duration * 1000) if isinstance(duration, (int, float)) else None
    return TtsSynthesisResult("completed", audio_url, audio_format, duration_ms, f"gradio-tts:{session_hash}")


def _audio_url(endpoint: ResourceEndpoint, value: Any) -> str:
    if isinstance(value, dict):
        nested = value.get("value")
        if isinstance(nested, (dict, str)):
            return _audio_url(endpoint, nested)
        for key in ("url", "path"):
            item = value.get(key)
            if isinstance(item, str) and item:
                return _normalize_audio_url(endpoint, item)
    if isinstance(value, str) and value:
        return _normalize_audio_url(endpoint, value)
    raise RuntimeError(f"Gradio TTS output does not contain an audio file: {value!r}")


def _normalize_audio_url(endpoint: ResourceEndpoint, value: str) -> str:
    if value.startswith(("http://", "https://", "file://", "mock://")):
        return value
    if value.startswith("/gradio_api/") or value.startswith("/file="):
        return urljoin(endpoint.url.rstrip("/") + "/", value.lstrip("/"))
    if value.startswith("/"):
        return urljoin(endpoint.url.rstrip("/") + "/", "gradio_api/file=" + quote(value, safe=""))
    return urljoin(endpoint.url.rstrip("/") + "/", value)


def _audio_format(audio_url: str, payload: dict[str, Any], endpoint: ResourceEndpoint) -> str:
    suffix = Path(urlparse(audio_url).path).suffix.lstrip(".")
    if suffix:
        return suffix
    if isinstance(payload.get("format"), str):
        return payload["format"]
    if isinstance(endpoint.options.get("default_format"), str):
        return endpoint.options["default_format"]
    return "wav"


def _endpoint_url(endpoint: ResourceEndpoint, option_name: str, default_path: str) -> str:
    path = endpoint.options.get(option_name)
    if not isinstance(path, str) or not path:
        path = default_path
    return urljoin(endpoint.url.rstrip("/") + "/", path.lstrip("/"))


def _int_option(endpoint: ResourceEndpoint, option_name: str, default: int) -> int:
    value = endpoint.options.get(option_name)
    return value if isinstance(value, int) and value >= 0 else default


def _is_filedata(value: Any) -> bool:
    return isinstance(value, dict) and value.get("meta") == {"_type": "gradio.FileData"}


def _mime_type(path: Path) -> str:
    return mimetypes.guess_type(path.name)[0] or "application/octet-stream"


def _tts_env_path() -> Path:
    return config_env_path("tts.env")
