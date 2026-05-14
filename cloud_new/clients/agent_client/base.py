from __future__ import annotations

from collections.abc import AsyncIterator
from typing import Protocol

from .types import AgentRequest, AgentResult, AgentStreamEvent


class AgentClient(Protocol):
    async def run(self, request: AgentRequest) -> AgentResult:
        ...

    async def stream(self, request: AgentRequest) -> AsyncIterator[AgentStreamEvent]:
        ...

    async def close(self, *, drain: bool = True, timeout_s: float = 10.0) -> None:
        ...
