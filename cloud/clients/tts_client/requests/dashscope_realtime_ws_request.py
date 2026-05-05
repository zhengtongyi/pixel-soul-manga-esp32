from __future__ import annotations

from typing import Any

from clients.agent_client.resolver import ResourceEndpoint

from ..types import TtsSynthesisResult


class DashScopeRealtimeWsRequest:
    api_format = "dashscope_realtime_ws"

    def run(self, endpoint: ResourceEndpoint, payload: dict[str, Any]) -> TtsSynthesisResult:
        raise RuntimeError(f"DashScope realtime TTS WebSocket is not implemented: {endpoint.resource_id}")
