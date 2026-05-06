from __future__ import annotations

import hashlib
import json
import os
import time
from pathlib import Path
from typing import Any
from urllib import error, parse, request

from ..resolver import ResourceEndpoint
from ..types import AgentRunResult


from collections.abc import Generator


class HermesRequest:
    backend = "hermes"

    def run(self, endpoint: ResourceEndpoint, payload: dict[str, Any]) -> AgentRunResult:
        return run(endpoint, payload)

    def run_streaming(self, endpoint: ResourceEndpoint, payload: dict[str, Any]) -> Generator[dict[str, Any], None, None]:
        yield from run_streaming(endpoint, payload)


class HttpJsonRequest(HermesRequest):
    backend = "http_json"


def run(endpoint: ResourceEndpoint, payload: dict[str, Any]) -> AgentRunResult:
    body_payload, headers = _build_request(endpoint, payload)
    body = json.dumps(body_payload, ensure_ascii=False).encode("utf-8")
    req = request.Request(endpoint.url, data=body, headers=headers, method="POST")

    timeout_ms = payload.get("timeout_ms") if isinstance(payload.get("timeout_ms"), int) else endpoint.timeout_ms
    t_start = time.monotonic()
    try:
        with request.urlopen(req, timeout=timeout_ms / 1000) as resp:
            t_headers = time.monotonic()
            raw_response = resp.read()
            t_read = time.monotonic()
            response = json.loads(raw_response.decode("utf-8"))
            t_parsed = time.monotonic()
            diagnostics = _build_diagnostics(endpoint, body, raw_response, resp.headers, t_start, t_headers, t_read, t_parsed)
    except error.HTTPError as exc:
        message = exc.read().decode("utf-8", errors="replace")
        raise RuntimeError(f"Hermes HTTP request failed: {exc.code} {message}") from exc

    return _to_result(response, diagnostics)


def run_streaming(endpoint: ResourceEndpoint, payload: dict[str, Any]) -> Generator[dict[str, Any], None, None]:
    body_payload, headers = _build_request(endpoint, payload)
    body_payload["stream"] = True
    body = json.dumps(body_payload, ensure_ascii=False).encode("utf-8")
    req = request.Request(endpoint.url, data=body, headers=headers, method="POST")
    timeout_ms = payload.get("timeout_ms") if isinstance(payload.get("timeout_ms"), int) else endpoint.timeout_ms

    t_start = time.monotonic()
    first_token_ms = None
    full_text = ""
    response_bytes = 0
    try:
        with request.urlopen(req, timeout=timeout_ms / 1000) as resp:
            t_headers = time.monotonic()
            for raw_line in resp:
                line = raw_line.decode("utf-8", errors="replace").strip()
                response_bytes += len(raw_line)
                if not line.startswith("data:"):
                    continue
                data_text = line[5:].strip()
                if data_text == "[DONE]":
                    break
                try:
                    data = json.loads(data_text)
                except json.JSONDecodeError:
                    continue
                delta = _extract_sse_delta(data)
                if not delta:
                    continue
                if first_token_ms is None:
                    first_token_ms = (time.monotonic() - t_start) * 1000
                full_text += delta
                yield {"delta": delta, "first_token_ms": first_token_ms}
    except error.HTTPError as exc:
        message = exc.read().decode("utf-8", errors="replace")
        raise RuntimeError(f"Hermes SSE request failed: {exc.code} {message}") from exc

    t_done = time.monotonic()
    yield {
        "done": True,
        "full_text": full_text,
        "first_token_ms": first_token_ms,
        "done_ms": (t_done - t_start) * 1000,
        "ttfb_ms": (t_headers - t_start) * 1000,
        "response_bytes": response_bytes,
    }


def _extract_sse_delta(data: dict[str, Any]) -> str:
    choices = data.get("choices")
    if isinstance(choices, list) and choices:
        first = choices[0]
        if isinstance(first, dict):
            delta = first.get("delta")
            if isinstance(delta, dict) and isinstance(delta.get("content"), str):
                return delta["content"]
            if isinstance(first.get("text"), str):
                return first["text"]
    return ""


def _build_request(endpoint: ResourceEndpoint, payload: dict[str, Any]) -> tuple[dict[str, Any], dict[str, str]]:
    headers = {"Content-Type": "application/json"}
    api_format = endpoint.options.get("api_format")
    if api_format == "openai_chat" or endpoint.url.rstrip("/").endswith("/chat/completions"):
        api_key = _resolve_api_key(endpoint)
        if api_key:
            headers["Authorization"] = f"Bearer {api_key}"
        session_id = payload.get("session_id")
        if isinstance(session_id, str) and session_id:
            headers["X-Hermes-Session-Id"] = _derive_hermes_session_id(
                payload.get("user_id"),
                payload.get("device_id"),
                session_id,
            )
        return {
            "model": payload.get("model") or endpoint.model or "hermes-agent",
            "messages": [{"role": "user", "content": payload["task"]}],
            "stream": False,
        }, headers
    return payload, headers


def _build_diagnostics(
    endpoint: ResourceEndpoint,
    request_body: bytes,
    response_body: bytes,
    response_headers: Any,
    t_start: float,
    t_headers: float,
    t_read: float,
    t_parsed: float,
) -> dict[str, Any]:
    parsed_url = parse.urlparse(endpoint.url)
    host = parsed_url.hostname or ""
    return {
        "agent_http_total_ms": (t_parsed - t_start) * 1000,
        "agent_http_ttfb_ms": (t_headers - t_start) * 1000,
        "agent_http_read_ms": (t_read - t_headers) * 1000,
        "agent_json_parse_ms": (t_parsed - t_read) * 1000,
        "agent_request_bytes": len(request_body),
        "agent_response_bytes": len(response_body),
        "agent_endpoint_host": host,
        "agent_endpoint_is_loopback": host in {"127.0.0.1", "localhost", "::1"},
        "agent_response_headers": _selected_response_headers(response_headers),
    }


def _selected_response_headers(response_headers: Any) -> dict[str, str]:
    selected = {}
    for key, value in response_headers.items():
        if key.lower() in {"server-timing", "x-request-id", "x-hermes-request-id"}:
            selected[key] = value
    return selected


def _derive_hermes_session_id(
    user_id: Any,
    device_id: Any,
    session_id: str,
) -> str:
    """Derive a stable Hermes session ID from (user_id, device_id, session_id).

    Hashing the triple prevents session collision when different users or devices
    happen to use the same session_id string.
    """
    parts: list[str] = []
    if isinstance(user_id, str) and user_id:
        parts.append(user_id)
    if isinstance(device_id, str) and device_id:
        parts.append(device_id)
    parts.append(session_id)
    return hashlib.sha256(":".join(parts).encode("utf-8")).hexdigest()


def _read_env_or_agent_env(name: str) -> str | None:
    value = os.environ.get(name)
    if value:
        return value
    try:
        for line in _agent_env_path().read_text(encoding="utf-8").splitlines():
            if line.startswith(f"{name}="):
                return line.split("=", 1)[1].strip() or None
    except FileNotFoundError:
        return None
    return None


def _resolve_api_key(endpoint: ResourceEndpoint) -> str | None:
    api_key_env = endpoint.options.get("api_key_env")
    if isinstance(api_key_env, str) and api_key_env:
        return _read_env_or_agent_env(api_key_env)
    return None


def _agent_env_path() -> Path:
    return Path(__file__).resolve().parents[3] / "configs" / "agent.env"


def _to_result(response: Any, diagnostics: dict[str, Any] | None = None) -> AgentRunResult:
    if not isinstance(response, dict):
        return AgentRunResult("completed", str(response), [], None, diagnostics)

    if response.get("ok") is False:
        err = response.get("error")
        if isinstance(err, dict):
            message = err.get("message") or err.get("code") or "Hermes request failed"
        else:
            message = "Hermes request failed"
        raise RuntimeError(str(message))

    data = response.get("data") if isinstance(response.get("data"), dict) else response
    status = data.get("status") if isinstance(data.get("status"), str) else "completed"
    summary = _extract_summary(data)
    artifacts = data.get("artifacts") if isinstance(data.get("artifacts"), list) else []
    logs_ref = data.get("logs_ref") if isinstance(data.get("logs_ref"), str) else None
    return AgentRunResult(status, summary, artifacts, logs_ref, diagnostics)


def _extract_summary(data: dict[str, Any]) -> str:
    choice_summary = _extract_openai_choice(data)
    if choice_summary:
        return choice_summary
    for key in ("summary", "content", "text", "message", "response", "output"):
        value = data.get(key)
        if isinstance(value, str) and value:
            return value
    return json.dumps(data, ensure_ascii=False)


def _extract_openai_choice(data: dict[str, Any]) -> str | None:
    choices = data.get("choices")
    if not isinstance(choices, list) or not choices:
        return None
    first = choices[0]
    if not isinstance(first, dict):
        return None
    message = first.get("message")
    if isinstance(message, dict) and isinstance(message.get("content"), str):
        return message["content"]
    if isinstance(first.get("text"), str):
        return first["text"]
    return None
