from __future__ import annotations

from dataclasses import dataclass, field
from typing import Any


@dataclass(frozen=True)
class AgentRequestMetadata:
    device_id: str
    session_id: str
    turn_id: str | None = None
    agent_session_key: str | None = None
    trace_id: str | None = None


@dataclass(frozen=True)
class AgentRequest:
    user_text: str
    metadata: AgentRequestMetadata
    agent_hint: str | None = None
    mode: str = "session"
    model: str | None = None
    timeout_s: float | None = None


@dataclass(frozen=True)
class AgentTiming:
    started_at_ms: int
    ended_at_ms: int
    latency_ms: int
    first_token_ms: int | None = None
    provider_latency_ms: int | None = None


@dataclass(frozen=True)
class AgentProviderInfo:
    provider: str
    model: str | None = None
    request_id: str | None = None
    raw: dict[str, Any] = field(default_factory=dict)


@dataclass(frozen=True)
class AgentResult:
    reply_text: str
    status: str
    artifacts: list[Any]
    timing: AgentTiming
    provider_info: AgentProviderInfo


@dataclass(frozen=True)
class AgentStreamEvent:
    event_type: str
    delta: str | None = None
    full_text: str | None = None
    timing: AgentTiming | None = None
    provider_info: AgentProviderInfo | None = None
    raw: dict[str, Any] = field(default_factory=dict)
