from __future__ import annotations

import json
from typing import Any
from urllib import error, request

from clients.agent_client.resolver import ResourceEndpoint

from ..types import TtsSynthesisResult


class HttpJsonRequest:
    api_format = "http_json"

    def run(self, endpoint: ResourceEndpoint, payload: dict[str, Any]) -> TtsSynthesisResult:
        body = json.dumps(_to_request_body(payload), ensure_ascii=False).encode("utf-8")
        req = request.Request(
            endpoint.url,
            data=body,
            headers={"Content-Type": "application/json"},
            method="POST",
        )

        try:
            timeout_ms = payload.get("timeout_ms") if isinstance(payload.get("timeout_ms"), int) else endpoint.timeout_ms
            with request.urlopen(req, timeout=timeout_ms / 1000) as resp:
                response = json.loads(resp.read().decode("utf-8"))
        except error.HTTPError as exc:
            message = exc.read().decode("utf-8", errors="replace")
            raise RuntimeError(f"TTS HTTP request failed: {exc.code} {message}") from exc

        return _to_result(response, payload)


def _to_request_body(payload: dict[str, Any]) -> dict[str, Any]:
    body = {
        "text": payload["text"],
        "timeout_ms": payload["timeout_ms"],
    }
    for key in ("voice", "format", "model", "metadata"):
        if key in payload:
            body[key] = payload[key]
    return body


def _to_result(response: Any, payload: dict[str, Any]) -> TtsSynthesisResult:
    if not isinstance(response, dict):
        raise RuntimeError(f"TTS HTTP response must be JSON object: {response!r}")

    if response.get("ok") is False:
        err = response.get("error")
        if isinstance(err, dict):
            message = err.get("message") or err.get("code") or "TTS HTTP request failed"
        else:
            message = "TTS HTTP request failed"
        raise RuntimeError(str(message))

    data = response.get("data") if isinstance(response.get("data"), dict) else response
    audio_url = data.get("audio_url") or data.get("url") or data.get("file") or data.get("ref")
    if not isinstance(audio_url, str) or not audio_url:
        raise RuntimeError(f"TTS HTTP response missing audio_url: {response!r}")

    audio_format = data.get("format") if isinstance(data.get("format"), str) else payload.get("format", "mp3")
    duration_ms = data.get("duration_ms") if isinstance(data.get("duration_ms"), int) else None
    logs_ref = data.get("logs_ref") or data.get("request_id") or data.get("id")
    if not isinstance(logs_ref, str):
        logs_ref = None
    status = data.get("status") if isinstance(data.get("status"), str) else "completed"
    return TtsSynthesisResult(status, audio_url, str(audio_format), duration_ms, logs_ref)
