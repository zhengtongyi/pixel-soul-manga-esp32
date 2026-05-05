from __future__ import annotations

from typing import Any

from clients.agent_client.resolver import ResourceEndpoint

from ..types import TtsSynthesisResult


class MockRequest:
    api_format = "mock"

    def run(self, endpoint: ResourceEndpoint, payload: dict[str, Any]) -> TtsSynthesisResult:
        audio_format = payload.get("format") if isinstance(payload.get("format"), str) else "mp3"
        return TtsSynthesisResult(
            status="completed",
            audio_url=f"mock://tts/{endpoint.resource_id}.{audio_format}",
            format=audio_format,
            duration_ms=None,
            logs_ref=f"mock://{endpoint.resource_id}",
        )
