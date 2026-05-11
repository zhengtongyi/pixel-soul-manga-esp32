from __future__ import annotations

import time
from dataclasses import asdict, dataclass, field
from typing import Any, Protocol


@dataclass(frozen=True)
class SessionEvent:
    type: str
    device_id: str
    session_id: str | None
    turn_id: str | None = None
    timestamp_ms: int = field(default_factory=lambda: int(time.time() * 1000))
    data: dict[str, Any] = field(default_factory=dict)

    def to_dict(self) -> dict[str, Any]:
        return asdict(self)


class EventSink(Protocol):
    def send_event(self, device_id: str, event: SessionEvent) -> None:
        ...

    def send_binary(self, device_id: str, payload: bytes) -> None:
        ...

    def is_connected(self, device_id: str) -> bool:
        ...


class NoopEventSink:
    def send_event(self, device_id: str, event: SessionEvent) -> None:
        return

    def send_binary(self, device_id: str, payload: bytes) -> None:
        return

    def is_connected(self, device_id: str) -> bool:
        return False


class RecordingEventSink:
    def __init__(self):
        self.events: list[SessionEvent] = []
        self.binary_payloads: list[bytes] = []

    def send_event(self, device_id: str, event: SessionEvent) -> None:
        self.events.append(event)

    def send_binary(self, device_id: str, payload: bytes) -> None:
        self.binary_payloads.append(payload)

    def is_connected(self, device_id: str) -> bool:
        return True
