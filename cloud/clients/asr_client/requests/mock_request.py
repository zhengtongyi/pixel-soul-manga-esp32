from __future__ import annotations

from typing import Any

from clients.agent_client.resolver import ResourceEndpoint

from ..types import AsrTranscriptionResult


class MockRequest:
    api_format = "mock"

    def run(self, endpoint: ResourceEndpoint, payload: dict[str, Any]) -> AsrTranscriptionResult:
        language = payload.get("language") if isinstance(payload.get("language"), str) else None
        return AsrTranscriptionResult(
            status="completed",
            text=f"mock asr text: {payload['audio_ref']}",
            language=language,
            duration_ms=None,
            segments=[],
            logs_ref=f"mock://{endpoint.resource_id}",
        )
