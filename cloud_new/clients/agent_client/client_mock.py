from __future__ import annotations

from dataclasses import dataclass

from .errors import (
    AGENT_INVALID_CONFIG,
    AGENT_UNSUPPORTED_FEATURE,
    AgentInputError,
    AgentUnsupportedFeatureError,
)
from .time_utils import now_ms
from .types import AgentProviderInfo, AgentRequest, AgentResult, AgentStreamEvent, AgentTiming
from .validation import validate_agent_request


@dataclass(frozen=True)
class MockAgentConfig:
    max_text_chars: int | None = 4000
    timeout_s: float = 5.0
    streaming: bool = True


class MockAgentClient:
    provider = "mock"

    def __init__(self, config: MockAgentConfig | None = None) -> None:
        self.config = config or MockAgentConfig()
        self._validate_config()

    async def run(self, request: AgentRequest) -> AgentResult:
        validate_agent_request(request, provider=self.provider, max_text_chars=self.config.max_text_chars)
        started_at_ms = now_ms()
        reply_text = self._reply_text(request)
        ended_at_ms = now_ms()
        return AgentResult(
            reply_text=reply_text,
            status="completed",
            artifacts=[],
            timing=AgentTiming(
                started_at_ms=started_at_ms,
                ended_at_ms=ended_at_ms,
                latency_ms=ended_at_ms - started_at_ms,
                provider_latency_ms=0,
            ),
            provider_info=AgentProviderInfo(
                provider=self.provider,
                model=request.model or "mock-agent",
                raw={
                    "trace_id": request.metadata.trace_id,
                    "turn_id": request.metadata.turn_id,
                    "mode": request.mode,
                },
            ),
        )

    async def stream(self, request: AgentRequest):
        if not self.config.streaming:
            raise AgentUnsupportedFeatureError(
                AGENT_UNSUPPORTED_FEATURE,
                "mock Agent provider does not support streaming",
                provider=self.provider,
            )
        validate_agent_request(request, provider=self.provider, max_text_chars=self.config.max_text_chars)
        started_at_ms = now_ms()
        reply_text = self._reply_text(request)
        first_token_ms = 0
        for chunk in _chunk_text(reply_text):
            yield AgentStreamEvent(event_type="delta", delta=chunk, raw={"first_token_ms": first_token_ms})
        ended_at_ms = now_ms()
        yield AgentStreamEvent(
            event_type="done",
            full_text=reply_text,
            timing=AgentTiming(
                started_at_ms=started_at_ms,
                ended_at_ms=ended_at_ms,
                latency_ms=ended_at_ms - started_at_ms,
                first_token_ms=first_token_ms,
                provider_latency_ms=0,
            ),
            provider_info=AgentProviderInfo(
                provider=self.provider,
                model=request.model or "mock-agent",
                raw={
                    "trace_id": request.metadata.trace_id,
                    "turn_id": request.metadata.turn_id,
                    "mode": request.mode,
                },
            ),
        )

    async def close(self, *, drain: bool = True, timeout_s: float = 10.0) -> None:
        return None

    def _validate_config(self) -> None:
        if self.config.max_text_chars is not None and self.config.max_text_chars <= 0:
            raise AgentInputError(AGENT_INVALID_CONFIG, "mock max_text_chars must be > 0", provider=self.provider)
        if self.config.timeout_s <= 0:
            raise AgentInputError(AGENT_INVALID_CONFIG, "mock timeout_s must be > 0", provider=self.provider)

    def _reply_text(self, request: AgentRequest) -> str:
        text = request.user_text.strip()
        if request.agent_hint and request.agent_hint.strip():
            return f"mock-agent: {text} ({request.agent_hint.strip()})"
        return f"mock-agent: {text}"


def _chunk_text(text: str):
    for index in range(0, len(text), 4):
        yield text[index : index + 4]
