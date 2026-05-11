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


class McpStreamableHttpRequest:
    api_format = "mcp_streamable_http"

    def run(self, endpoint: ResourceEndpoint, payload: dict[str, Any]) -> TtsSynthesisResult:
        timeout_ms = payload.get("timeout_ms") if isinstance(payload.get("timeout_ms"), int) else endpoint.timeout_ms
        session_hash = "mcp" + uuid.uuid4().hex[:12]
        tool_name = endpoint.options.get("mcp_tool_name")
        if not isinstance(tool_name, str) or not tool_name:
            raise RuntimeError(f"MCP TTS resource {endpoint.resource_id} requires mcp_tool_name")
        arguments = _build_arguments(endpoint, payload, timeout_ms)
        mcp_url = endpoint.url.rstrip("/") + "/gradio_api/mcp/"
        response = _tools_call(mcp_url, tool_name, arguments, timeout_ms, endpoint, session_hash)
        return _to_result(endpoint, response, payload, session_hash)


def _build_arguments(endpoint: ResourceEndpoint, payload: dict[str, Any], timeout_ms: int) -> dict[str, Any]:
    specs = endpoint.options.get("data_spec")
    if not isinstance(specs, list) or not specs:
        return {"text_input": payload["text"]}
    args: dict[str, Any] = {}
    for spec in specs:
        if not isinstance(spec, dict):
            continue
        key = spec.get("key")
        if not isinstance(key, str) or not key:
            continue
        kind = spec.get("kind", "text")
        if kind == "text":
            args[key] = payload["text"]
        elif kind == "voice":
            args[key] = payload.get("voice") or endpoint.options.get("default_voice") or spec.get("default", "")
        elif kind == "format":
            args[key] = payload.get("format") or endpoint.options.get("default_format") or spec.get("default", "mp3")
        elif kind == "model":
            args[key] = payload.get("model") or endpoint.model or spec.get("default", "")
        elif kind == "metadata":
            metadata = payload.get("metadata") if isinstance(payload.get("metadata"), dict) else {}
            meta_key = spec.get("metadata_key") or key
            args[key] = metadata.get(meta_key, spec.get("default", ""))
        elif kind == "option":
            args[key] = endpoint.options.get(key, spec.get("default", ""))
        elif kind == "file":
            source = _file_source(spec, payload)
            if source is None or source == "":
                if spec.get("required") is True:
                    raise RuntimeError(f"MCP TTS resource requires file: {key}")
                continue
            args[key] = _file_url(endpoint, str(source), timeout_ms, key)
        elif kind == "bool":
            metadata = payload.get("metadata") if isinstance(payload.get("metadata"), dict) else {}
            meta_key = spec.get("metadata_key") or key
            args[key] = bool(metadata.get(meta_key, spec.get("default", False)))
        elif kind == "number":
            metadata = payload.get("metadata") if isinstance(payload.get("metadata"), dict) else {}
            meta_key = spec.get("metadata_key") or key
            args[key] = float(metadata.get(meta_key, spec.get("default", 0)))
        else:
            args[key] = spec.get("default", "")
    return args


def _file_source(spec: dict[str, Any], payload: dict[str, Any]) -> Any:
    metadata = payload.get("metadata") if isinstance(payload.get("metadata"), dict) else {}
    key = spec.get("key")
    if isinstance(key, str) and key in metadata:
        return metadata[key]
    return spec.get("default")


def _file_url(endpoint: ResourceEndpoint, source: str, timeout_ms: int, param_key: str) -> str:
    if source.startswith(("http://", "https://")):
        parsed = urlparse(source)
        name = Path(parsed.path).name or "prompt.wav"
        mime_type = mimetypes.guess_type(name)[0] or "audio/wav"
        if endpoint.options.get("upload_files") is False:
            return source
        with request.urlopen(source, timeout=timeout_ms / 1000) as resp:
            data = resp.read()
        _validate_prompt_audio(endpoint, name, data)
        result = _upload_to_mcp(endpoint, name, data, mime_type, param_key, timeout_ms)
        return result.get("url", result.get("path", source))

    path = Path(source.removeprefix("file://"))
    if not path.is_file():
        raise RuntimeError(f"MCP TTS file not found: {source}")
    data = path.read_bytes()
    _validate_prompt_audio(endpoint, path.name, data)
    result = _upload_to_mcp(endpoint, path.name, data, _mime_type(path), param_key, timeout_ms)
    return result.get("url", result.get("path", source))


def _validate_prompt_audio(endpoint: ResourceEndpoint, filename: str, data: bytes) -> None:
    min_rate = endpoint.options.get("min_prompt_sample_rate")
    if not isinstance(min_rate, int):
        return
    try:
        with wave.open(io.BytesIO(data), "rb") as audio:
            sample_rate = audio.getframerate()
    except wave.Error as exc:
        raise RuntimeError(f"MCP TTS prompt audio must be WAV: {filename}") from exc
    if sample_rate < min_rate:
        raise RuntimeError(f"MCP TTS prompt audio sample rate {sample_rate} below {min_rate}: {filename}")


def _upload_to_mcp(endpoint: ResourceEndpoint, filename: str, data: bytes, mime_type: str, param_key: str, timeout_ms: int) -> dict[str, Any]:
    boundary = "----WebKitFormBoundary" + uuid.uuid4().hex
    body_parts = [
        f"--{boundary}\r\n".encode(),
        f'Content-Disposition: form-data; name="files"; filename="{filename}"\r\n'.encode(),
        f"Content-Type: {mime_type}\r\n\r\n".encode(),
        data,
        f"\r\n--{boundary}--\r\n".encode(),
    ]
    body = b"".join(body_parts)
    upload_path = endpoint.options.get("upload_path") or "/gradio_api/upload"
    upload_url = urljoin(endpoint.url.rstrip("/") + "/", upload_path.lstrip("/"))
    req = request.Request(
        upload_url,
        data=body,
        headers=_headers(endpoint, content_type=f"multipart/form-data; boundary={boundary}"),
        method="POST",
    )
    try:
        with request.urlopen(req, timeout=timeout_ms / 1000) as resp:
            response = json.loads(resp.read().decode("utf-8"))
    except error.HTTPError as exc:
        message = exc.read().decode("utf-8", errors="replace")
        raise RuntimeError(f"MCP TTS upload failed: {exc.code} {message}") from exc
    if not isinstance(response, list) or not response or not isinstance(response[0], str):
        raise RuntimeError(f"MCP TTS upload unexpected response: {response!r}")
    url = _gradio_file_url(endpoint, response[0])
    return {"path": response[0], "url": url, "orig_name": filename, "mime_type": mime_type,
            "meta": {"_type": "gradio.FileData"}}


def _headers(endpoint: ResourceEndpoint, *, content_type: str | None = None, accept: str | None = None) -> dict[str, str]:
    hdrs = {"User-Agent": "Mozilla/5.0"}
    if content_type:
        hdrs["Content-Type"] = content_type
    if accept:
        hdrs["Accept"] = accept
    cookie_env = endpoint.options.get("cookie_env")
    if isinstance(cookie_env, str):
        cookie = resolve_env_value(cookie_env, _tts_env_path())
        if cookie:
            hdrs["Cookie"] = cookie
    return hdrs


def _gradio_file_url(endpoint: ResourceEndpoint, value: str) -> str:
    if value.startswith(("http://", "https://")):
        return value
    if value.startswith("/gradio_api/") or value.startswith("/file="):
        return urljoin(endpoint.url.rstrip("/") + "/", value.lstrip("/"))
    if value.startswith("/"):
        return urljoin(endpoint.url.rstrip("/") + "/", "gradio_api/file=" + quote(value, safe=""))
    return urljoin(endpoint.url.rstrip("/") + "/", value)


def _tools_call(mcp_url: str, tool_name: str, arguments: dict[str, Any], timeout_ms: int,
                endpoint: ResourceEndpoint, session_hash: str) -> dict[str, Any]:
    _mcp_initialize(endpoint, mcp_url)

    body = json.dumps({
        "jsonrpc": "2.0",
        "id": session_hash,
        "method": "tools/call",
        "params": {"name": tool_name, "arguments": arguments},
    }, ensure_ascii=False).encode("utf-8")

    req = request.Request(
        mcp_url, data=body,
        headers=_headers(endpoint, content_type="application/json", accept="text/event-stream, application/json"),
        method="POST",
    )
    try:
        with request.urlopen(req, timeout=timeout_ms / 1000) as resp:
            return _parse_mcp_sse(resp.read().decode("utf-8"), session_hash)
    except error.HTTPError as exc:
        message = exc.read().decode("utf-8", errors="replace")
        raise RuntimeError(f"MCP tools/call failed: {exc.code} {message}") from exc


_MCP_INITIALIZED: set[str] = set()


def _mcp_initialize(endpoint: ResourceEndpoint, mcp_url: str) -> None:
    if mcp_url in _MCP_INITIALIZED:
        return
    req_id = "init-" + uuid.uuid4().hex[:8]
    body = json.dumps({
        "jsonrpc": "2.0",
        "id": req_id,
        "method": "initialize",
        "params": {
            "protocolVersion": "2024-11-05",
            "capabilities": {},
            "clientInfo": {"name": "esp32-tts-client", "version": "1.0"},
        },
    }, ensure_ascii=False).encode("utf-8")
    req = request.Request(
        mcp_url, data=body,
        headers=_headers(endpoint, content_type="application/json", accept="application/json, text/event-stream"),
        method="POST",
    )
    try:
        with request.urlopen(req, timeout=30) as resp:
            result = _parse_mcp_sse(resp.read().decode("utf-8"), req_id)
    except error.HTTPError as exc:
        message = exc.read().decode("utf-8", errors="replace")
        raise RuntimeError(f"MCP initialize failed: {exc.code} {message}") from exc
    if not isinstance(result.get("protocolVersion"), str):
        raise RuntimeError(f"MCP initialize unexpected response: {result!r}")
    _MCP_INITIALIZED.add(mcp_url)


def _parse_mcp_sse(text: str, expected_id: str) -> dict[str, Any]:
    last_data: Any = None
    for line in text.splitlines():
        if not line.startswith("data: "):
            continue
        data_text = line.removeprefix("data: ").strip()
        if not data_text:
            continue
        try:
            parsed = json.loads(data_text)
        except json.JSONDecodeError:
            continue
        if isinstance(parsed, dict) and parsed.get("id") == expected_id:
            if "result" in parsed:
                return parsed["result"]
            if "error" in parsed:
                raise RuntimeError(f"MCP error: {parsed['error']}")
        last_data = parsed
    if isinstance(last_data, dict):
        if "result" in last_data:
            return last_data["result"]
        if "error" in last_data:
            raise RuntimeError(f"MCP error: {last_data['error']}")
    raise RuntimeError(f"MCP SSE stream returned no data for id={expected_id}: {text[:500]}")


def _to_result(endpoint: ResourceEndpoint, mcp_result: dict[str, Any], payload: dict[str, Any], session_hash: str) -> TtsSynthesisResult:
    content = mcp_result.get("content")
    if not isinstance(content, list) or not content:
        raise RuntimeError(f"MCP tools/call result missing content: {mcp_result!r}")
    if mcp_result.get("isError") is True:
        text = content[0].get("text", "") if content else ""
        raise RuntimeError(f"MCP tools/call error: {text}")
    audio_value = _extract_audio_url(endpoint, content)
    audio_format = _audio_format(audio_value, payload, endpoint)
    return TtsSynthesisResult("completed", audio_value, audio_format, None, f"mcp-tts:{session_hash}")


def _extract_audio_url(endpoint: ResourceEndpoint, content: list[dict[str, Any]]) -> str:
    for item in content:
        if isinstance(item, dict) and item.get("type") == "text":
            text = str(item.get("text", ""))
            if text.startswith(("http://", "https://")):
                return text
            if text.startswith("/"):
                return urljoin(endpoint.url.rstrip("/") + "/", text.lstrip("/"))
            # Some servers return a JSON/Python repr of a file object list
            parsed = _try_parse_file_list(text)
            if parsed:
                return parsed
    for item in content:
        if isinstance(item, dict) and item.get("type") == "resource":
            uri = item.get("resource", {}).get("uri") if isinstance(item.get("resource"), dict) else None
            if isinstance(uri, str):
                return uri
    raise RuntimeError(f"MCP tools/call result has no audio URL: {content!r}")


def _try_parse_file_list(text: str) -> str | None:
    import ast as _ast
    for parser in (json.loads, _ast.literal_eval):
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
        elif isinstance(parsed, dict):
            url = parsed.get("url") or parsed.get("path")
            if isinstance(url, str):
                return url
    return None


def _audio_format(audio_url: str, payload: dict[str, Any], endpoint: ResourceEndpoint) -> str:
    suffix = Path(urlparse(audio_url).path).suffix.lstrip(".")
    if suffix:
        return suffix
    if isinstance(payload.get("format"), str):
        return payload["format"]
    if isinstance(endpoint.options.get("default_format"), str):
        return endpoint.options["default_format"]
    return "wav"


def _mime_type(path: Path) -> str:
    return mimetypes.guess_type(path.name)[0] or "application/octet-stream"


def _tts_env_path() -> Path:
    return config_env_path("tts.env")
