from __future__ import annotations

from typing import Protocol

from .types import AsrRequest, AsrResult


class AsrClient(Protocol):
    async def transcribe(self, request: AsrRequest) -> AsrResult:
        """Run one-shot ASR on a completed audio upload."""
        ...

