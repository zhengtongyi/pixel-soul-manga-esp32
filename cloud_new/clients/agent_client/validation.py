from __future__ import annotations

from .errors import (
    AGENT_INPUT_EMPTY,
    AGENT_INVALID_CONFIG,
    AGENT_PROVIDER_EMPTY_RESPONSE,
    AGENT_TEXT_TOO_LONG,
    AgentInputError,
    AgentProviderError,
)
from .types import AgentRequest, AgentRequestMetadata


def validate_agent_request(request: AgentRequest, *, provider: str, max_text_chars: int | None = None) -> None:
    if not isinstance(request.user_text, str) or not request.user_text.strip():
        raise AgentInputError(AGENT_INPUT_EMPTY, "Agent user_text must be a non-empty string", provider=provider)
    if max_text_chars is not None and len(request.user_text) > max_text_chars:
        raise AgentInputError(
            AGENT_TEXT_TOO_LONG,
            f"Agent user_text length exceeds provider limit: {len(request.user_text)} > {max_text_chars}",
            provider=provider,
        )
    if request.timeout_s is not None and request.timeout_s <= 0:
        raise AgentInputError(AGENT_INVALID_CONFIG, "Agent request timeout_s must be > 0", provider=provider)
    validate_agent_metadata(request.metadata, provider=provider)


def validate_agent_metadata(metadata: AgentRequestMetadata, *, provider: str) -> None:
    if not isinstance(metadata.device_id, str) or not metadata.device_id.strip():
        raise AgentInputError(AGENT_INVALID_CONFIG, "Agent metadata device_id must be configured", provider=provider)
    if not isinstance(metadata.session_id, str) or not metadata.session_id.strip():
        raise AgentInputError(AGENT_INVALID_CONFIG, "Agent metadata session_id must be configured", provider=provider)
    if metadata.agent_session_key is not None and not metadata.agent_session_key.strip():
        raise AgentInputError(AGENT_INVALID_CONFIG, "Agent metadata agent_session_key must be non-empty", provider=provider)


def validate_agent_result_text(text: str, *, provider: str) -> None:
    if not isinstance(text, str) or not text.strip():
        raise AgentProviderError(AGENT_PROVIDER_EMPTY_RESPONSE, "Agent provider returned empty reply text", provider=provider)
