from __future__ import annotations

from typing import Any

from ..resolver import ResourceEndpoint
from ..types import AgentRunResult
from . import hermes_request


class OpenClawRequest:
    backend = "openclaw"

    def run(self, endpoint: ResourceEndpoint, payload: dict[str, Any]) -> AgentRunResult:
        return run(endpoint, payload)


def run(endpoint: ResourceEndpoint, payload: dict[str, Any]) -> AgentRunResult:
    return hermes_request.run(endpoint, payload)
