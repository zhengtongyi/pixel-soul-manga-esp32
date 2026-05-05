from __future__ import annotations

from dataclasses import dataclass
from typing import Any


@dataclass(frozen=True)
class AsrTranscriptionResult:
    status: str
    text: str
    language: str | None
    duration_ms: int | None
    segments: list[Any]
    logs_ref: str | None
