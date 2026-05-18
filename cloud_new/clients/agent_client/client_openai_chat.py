from __future__ import annotations

import asyncio
import hashlib
import json
import os
import socket
import time
from collections.abc import AsyncIterator, Iterator
from dataclasses import dataclass
from pathlib import Path
from typing import Any
from urllib import error, parse, request as http_request

from .errors import (
    AGENT_INVALID_CONFIG,
    AGENT_PROVIDER_BAD_RESPONSE,
    AGENT_PROVIDER_HTTP_ERROR,
    AGENT_PROVIDER_TIMEOUT,
    AGENT_UNSUPPORTED_FEATURE,
    AgentInputError,
    AgentProviderError,
    AgentUnsupportedFeatureError,
)
from .time_utils import now_ms
from .types import AgentProviderInfo, AgentRequest, AgentResult, AgentStreamEvent, AgentTiming
from .validation import validate_agent_request, validate_agent_result_text

AGENT_ENV_PATH = Path(__file__).resolve().parents[2] / "configs" / "agent.env"


@dataclass(frozen=True)
class OpenAIChatAgentConfig:
    base_url: str = "http://127.0.0.1:8645/v1/chat/completions"
    model: str = "deepseek-v4-flash"
    api_key_env: str | None = "API_SERVER_KEY"
    session_header: str | None = "X-Hermes-Session-Id"
    max_text_chars: int | None = 4000
    timeout_s: float = 120.0
    streaming: bool = True
    hermes_profile: str | None = "deepseek-v4-flash"
    hermes_port: int | None = 8645


class OpenAIChatAgentClient:
    provider = "openai_chat"

    def __init__(self, config: OpenAIChatAgentConfig | None = None) -> None:
        self.config = config or OpenAIChatAgentConfig()
        self._validate_config()

    async def run(self, request_obj: AgentRequest) -> AgentResult:
        validate_agent_request(request_obj, provider=self.provider, max_text_chars=self.config.max_text_chars)
        return await asyncio.to_thread(self._run_sync, request_obj)

    async def stream(self, request_obj: AgentRequest) -> AsyncIterator[AgentStreamEvent]:
        if not self.config.streaming:
            raise AgentUnsupportedFeatureError(
                AGENT_UNSUPPORTED_FEATURE,
                "openai_chat Agent provider does not support streaming",
                provider=self.provider,
            )
        validate_agent_request(request_obj, provider=self.provider, max_text_chars=self.config.max_text_chars)
        iterator = self._stream_sync(request_obj)
        try:
            while True:
                event_obj = await asyncio.to_thread(_next_stream_event, iterator)
                if event_obj is None:
                    break
                yield event_obj
        finally:
            close = getattr(iterator, "close", None)
            if close is not None:
                try:
                    close()
                except ValueError as exc:
                    # 取消 turn 时 next() 可能仍在后台线程读 SSE；此时 close 会报 generator already executing。
                    if "generator already executing" not in str(exc):
                        raise

    async def close(self, *, drain: bool = True, timeout_s: float = 10.0) -> None:
        return None

    def _validate_config(self) -> None:
        if not self.config.base_url.strip():
            raise AgentInputError(AGENT_INVALID_CONFIG, "openai_chat base_url must be configured", provider=self.provider)
        parsed = parse.urlparse(self.config.base_url)
        if parsed.scheme not in {"http", "https"} or not parsed.netloc:
            raise AgentInputError(AGENT_INVALID_CONFIG, f"openai_chat base_url must be http(s): {self.config.base_url}", provider=self.provider)
        if not self.config.model.strip():
            raise AgentInputError(AGENT_INVALID_CONFIG, "openai_chat model must be configured", provider=self.provider)
        if self.config.max_text_chars is not None and self.config.max_text_chars <= 0:
            raise AgentInputError(AGENT_INVALID_CONFIG, "openai_chat max_text_chars must be > 0", provider=self.provider)
        if self.config.timeout_s <= 0:
            raise AgentInputError(AGENT_INVALID_CONFIG, "openai_chat timeout_s must be > 0", provider=self.provider)
        if self.config.hermes_port is not None and self.config.hermes_port <= 0:
            raise AgentInputError(AGENT_INVALID_CONFIG, "openai_chat hermes_port must be > 0", provider=self.provider)

    def _run_sync(self, request_obj: AgentRequest) -> AgentResult:
        started_at_ms = now_ms()
        provider_started = time.monotonic()
        payload, headers = self._build_payload_and_headers(request_obj, stream=False)
        body = json.dumps(payload, ensure_ascii=False).encode("utf-8")
        req = http_request.Request(self.config.base_url, data=body, headers=headers, method="POST")
        try:
            with http_request.urlopen(req, timeout=_effective_timeout_s(request_obj, self.config.timeout_s)) as resp:
                t_headers = time.monotonic()
                raw_response = resp.read()
                t_read = time.monotonic()
                response = json.loads(raw_response.decode("utf-8"))
                t_parsed = time.monotonic()
                response_headers = resp.headers
        except error.HTTPError as exc:
            message = exc.read().decode("utf-8", errors="replace")
            raise AgentProviderError(
                AGENT_PROVIDER_HTTP_ERROR,
                f"openai_chat Agent request failed: {exc.code} {_error_message(message)}",
                provider=self.provider,
                raw={"status": exc.code},
            ) from exc
        except (TimeoutError, socket.timeout) as exc:
            raise AgentProviderError(AGENT_PROVIDER_TIMEOUT, f"openai_chat Agent request timed out: {exc}", provider=self.provider) from exc
        except OSError as exc:
            raise AgentProviderError(AGENT_PROVIDER_HTTP_ERROR, f"openai_chat Agent request failed: {exc}", provider=self.provider) from exc
        except json.JSONDecodeError as exc:
            raise AgentProviderError(AGENT_PROVIDER_BAD_RESPONSE, f"openai_chat Agent response is not valid JSON: {exc}", provider=self.provider) from exc

        diagnostics = _build_diagnostics(
            self.config.base_url,
            body,
            raw_response,
            response_headers,
            provider_started,
            t_headers,
            t_read,
            t_parsed,
            self.config.hermes_profile,
            self.config.hermes_port,
        )
        reply_text, status, artifacts, request_id = _extract_result(response)
        validate_agent_result_text(reply_text, provider=self.provider)
        ended_at_ms = now_ms()
        return AgentResult(
            reply_text=reply_text,
            status=status,
            artifacts=artifacts,
            timing=AgentTiming(
                started_at_ms=started_at_ms,
                ended_at_ms=ended_at_ms,
                latency_ms=ended_at_ms - started_at_ms,
                provider_latency_ms=int((t_parsed - provider_started) * 1000),
            ),
            provider_info=AgentProviderInfo(
                provider=self.provider,
                model=_effective_model(request_obj, self.config.model),
                request_id=request_id,
                raw={
                    "diagnostics": diagnostics,
                    "trace_id": request_obj.metadata.trace_id,
                    "turn_id": request_obj.metadata.turn_id,
                },
            ),
        )

    def _stream_sync(self, request_obj: AgentRequest) -> Iterator[AgentStreamEvent]:
        started_at_ms = now_ms()
        provider_started = time.monotonic()
        payload, headers = self._build_payload_and_headers(request_obj, stream=True)
        body = json.dumps(payload, ensure_ascii=False).encode("utf-8")
        req = http_request.Request(self.config.base_url, data=body, headers=headers, method="POST")
        full_text = ""
        response_bytes = 0
        first_token_ms: int | None = None
        response_headers: Any = {}
        try:
            with http_request.urlopen(req, timeout=_effective_timeout_s(request_obj, self.config.timeout_s)) as resp:
                t_headers = time.monotonic()
                response_headers = resp.headers
                for raw_line in resp:
                    response_bytes += len(raw_line)
                    line = raw_line.decode("utf-8", errors="replace").strip()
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
                        first_token_ms = int((time.monotonic() - provider_started) * 1000)
                    full_text += delta
                    yield AgentStreamEvent(
                        event_type="delta",
                        delta=delta,
                        raw={"event": data, "first_token_ms": first_token_ms},
                    )
        except error.HTTPError as exc:
            message = exc.read().decode("utf-8", errors="replace")
            raise AgentProviderError(
                AGENT_PROVIDER_HTTP_ERROR,
                f"openai_chat Agent stream request failed: {exc.code} {_error_message(message)}",
                provider=self.provider,
                raw={"status": exc.code},
            ) from exc
        except (TimeoutError, socket.timeout) as exc:
            raise AgentProviderError(AGENT_PROVIDER_TIMEOUT, f"openai_chat Agent stream request timed out: {exc}", provider=self.provider) from exc
        except OSError as exc:
            raise AgentProviderError(AGENT_PROVIDER_HTTP_ERROR, f"openai_chat Agent stream request failed: {exc}", provider=self.provider) from exc

        validate_agent_result_text(full_text, provider=self.provider)
        t_done = time.monotonic()
        ended_at_ms = now_ms()
        diagnostics = {
            "agent_http_total_ms": (t_done - provider_started) * 1000,
            "agent_http_ttfb_ms": (t_headers - provider_started) * 1000,
            "agent_request_bytes": len(body),
            "agent_response_bytes": response_bytes,
            "agent_endpoint_host": parse.urlparse(self.config.base_url).hostname or "",
            "agent_response_headers": _selected_response_headers(response_headers),
            "configured_hermes_profile": self.config.hermes_profile,
            "configured_hermes_port": self.config.hermes_port,
        }
        yield AgentStreamEvent(
            event_type="done",
            full_text=full_text,
            timing=AgentTiming(
                started_at_ms=started_at_ms,
                ended_at_ms=ended_at_ms,
                latency_ms=ended_at_ms - started_at_ms,
                first_token_ms=first_token_ms,
                provider_latency_ms=int((t_done - provider_started) * 1000),
            ),
            provider_info=AgentProviderInfo(
                provider=self.provider,
                model=_effective_model(request_obj, self.config.model),
                raw={
                    "diagnostics": diagnostics,
                    "trace_id": request_obj.metadata.trace_id,
                    "turn_id": request_obj.metadata.turn_id,
                },
            ),
        )

    def _build_payload_and_headers(self, request_obj: AgentRequest, *, stream: bool) -> tuple[dict[str, Any], dict[str, str]]:
        headers = {"Content-Type": "application/json"}
        api_key = _resolve_api_key(self.config.api_key_env)
        if api_key:
            headers["Authorization"] = f"Bearer {api_key}"
        session_id = request_obj.metadata.agent_session_key or _derive_agent_session_key(
            request_obj.metadata.device_id,
            request_obj.metadata.session_id,
        )
        if self.config.session_header and session_id:
            headers[self.config.session_header] = session_id
        content = request_obj.user_text.strip()
        if request_obj.agent_hint and request_obj.agent_hint.strip():
            content = f"{content}\n\n[Agent hint]\n{request_obj.agent_hint.strip()}"
        return {
            "model": _effective_model(request_obj, self.config.model),
            "messages": [{"role": "user", "content": content}],
            "stream": stream,
        }, headers


def _next_stream_event(iterator: Iterator[AgentStreamEvent]) -> AgentStreamEvent | None:
    try:
        return next(iterator)
    except StopIteration:
        return None


def _effective_timeout_s(request_obj: AgentRequest, default_timeout_s: float) -> float:
    return request_obj.timeout_s if request_obj.timeout_s is not None else default_timeout_s


def _effective_model(request_obj: AgentRequest, default_model: str) -> str:
    return request_obj.model or default_model


def _resolve_api_key(api_key_env: str | None) -> str | None:
    if not api_key_env:
        return None
    value = os.environ.get(api_key_env)
    if value:
        return value
    env_path = AGENT_ENV_PATH
    try:
        for line in env_path.read_text(encoding="utf-8").splitlines():
            if line.startswith(f"{api_key_env}="):
                return line.split("=", 1)[1].strip() or None
    except FileNotFoundError:
        return None
    return None


def _derive_agent_session_key(device_id: str, session_id: str) -> str:
    return hashlib.sha256(f"{device_id}:{session_id}".encode("utf-8")).hexdigest()


def _build_diagnostics(
    url: str,
    request_body: bytes,
    response_body: bytes,
    response_headers: Any,
    t_start: float,
    t_headers: float,
    t_read: float,
    t_parsed: float,
    hermes_profile: str | None,
    hermes_port: int | None,
) -> dict[str, Any]:
    parsed_url = parse.urlparse(url)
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
        "configured_hermes_profile": hermes_profile,
        "configured_hermes_port": hermes_port,
    }


def _selected_response_headers(response_headers: Any) -> dict[str, str]:
    selected = {}
    for key, value in response_headers.items():
        if key.lower() in {"server-timing", "x-request-id", "x-hermes-request-id"}:
            selected[key] = value
    return selected


def _extract_result(response: Any) -> tuple[str, str, list[Any], str | None]:
    if not isinstance(response, dict):
        return str(response), "completed", [], None
    if response.get("ok") is False:
        err = response.get("error")
        if isinstance(err, dict):
            message = err.get("message") or err.get("code") or "openai_chat Agent request failed"
        else:
            message = "openai_chat Agent request failed"
        raise AgentProviderError(AGENT_PROVIDER_BAD_RESPONSE, str(message), provider=OpenAIChatAgentClient.provider, raw=response)

    data = response.get("data") if isinstance(response.get("data"), dict) else response
    summary = _extract_summary(data)
    status = data.get("status") if isinstance(data.get("status"), str) else "completed"
    artifacts = data.get("artifacts") if isinstance(data.get("artifacts"), list) else []
    request_id = data.get("id") if isinstance(data.get("id"), str) else None
    return summary, status, artifacts, request_id


def _extract_summary(data: dict[str, Any]) -> str:
    choice_summary = _extract_openai_choice(data)
    if choice_summary is not None:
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


def _error_message(raw: str) -> str:
    try:
        payload = json.loads(raw)
    except json.JSONDecodeError:
        return raw.strip()
    if isinstance(payload, dict):
        for key in ("message", "error", "detail"):
            value = payload.get(key)
            if isinstance(value, str):
                return value
        error_value = payload.get("error")
        if isinstance(error_value, dict):
            value = error_value.get("message") or error_value.get("code")
            if value:
                return str(value)
    return raw.strip()
