from __future__ import annotations

from dataclasses import dataclass
from typing import Any


@dataclass(frozen=True)
class AgentRunResult:
    status: str
    summary: str
    artifacts: list[Any]
    logs_ref: str | None
    diagnostics: dict[str, Any] | None = None
