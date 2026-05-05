from __future__ import annotations

from typing import Any

from ..resolver import ResourceEndpoint
from ..types import AgentRunResult


class MockRequest:
    backend = "mock"

    def run(self, endpoint: ResourceEndpoint, payload: dict[str, Any]) -> AgentRunResult:
        return run(endpoint, payload)


def run(endpoint: ResourceEndpoint, payload: dict[str, Any]) -> AgentRunResult:
    return AgentRunResult(
        status="completed",
        summary=f"mock agent ok: {payload['task']}",
        artifacts=[],
        logs_ref=f"mock://{endpoint.resource_id}",
    )
