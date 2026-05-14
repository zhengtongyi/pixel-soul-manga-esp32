from __future__ import annotations

from dataclasses import dataclass, field


@dataclass(frozen=True)
class SessionEvent:
    """Gateway 可转发的轻量 session 事件。"""

    event_type: str
    device_id: str
    session_id: str | None = None
    turn_id: str | None = None
    trace_id: str | None = None
    data: dict[str, object] = field(default_factory=dict)


@dataclass(frozen=True)
class ErrorEvent:
    device_id: str
    code: str
    message: str
    session_id: str | None = None
    turn_id: str | None = None
