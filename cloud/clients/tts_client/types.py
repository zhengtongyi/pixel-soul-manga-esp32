from __future__ import annotations

from dataclasses import dataclass


@dataclass(frozen=True)
class TtsSynthesisResult:
    status: str
    audio_url: str
    format: str
    duration_ms: int | None
    logs_ref: str | None
