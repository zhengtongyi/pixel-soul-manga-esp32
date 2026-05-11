from __future__ import annotations

from typing import Protocol

from .types import TtsRequest, TtsResult


class TtsClient(Protocol):
    async def synthesize(self, request: TtsRequest) -> TtsResult:
        """Synthesize one completed text request into provider raw audio."""
        ...

    async def close(self, *, drain: bool = True, timeout_s: float = 10.0) -> None:
        """Release provider resources and stop accepting new work."""
        ...
