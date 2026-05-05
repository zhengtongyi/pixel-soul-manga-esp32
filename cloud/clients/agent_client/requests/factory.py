from __future__ import annotations

from typing import Any, Protocol

from ..resolver import ResourceEndpoint
from ..types import AgentRunResult
from .hermes_request import HermesRequest, HttpJsonRequest
from .mock_request import MockRequest
from .openclaw_request import OpenClawRequest


class AgentRequestTool(Protocol):
    backend: str

    def run(self, endpoint: ResourceEndpoint, payload: dict[str, Any]) -> AgentRunResult:
        ...


def create_request_tools() -> dict[str, AgentRequestTool]:
    tools: list[AgentRequestTool] = [
        MockRequest(),
        HermesRequest(),
        OpenClawRequest(),
        HttpJsonRequest(),
    ]
    return {tool.backend: tool for tool in tools}
