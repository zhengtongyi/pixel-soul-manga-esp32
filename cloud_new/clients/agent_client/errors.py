from __future__ import annotations

from typing import Any


class AgentClientError(Exception):
    def __init__(
        self,
        code: str,
        message: str,
        *,
        provider: str | None = None,
        raw: Any | None = None,
    ) -> None:
        super().__init__(message)
        self.code = code
        self.message = message
        self.provider = provider
        self.raw = raw


class AgentInputError(AgentClientError):
    pass


class AgentProviderError(AgentClientError):
    pass


class AgentUnsupportedFeatureError(AgentClientError):
    pass


AGENT_INPUT_EMPTY = "agent_input_empty"
AGENT_TEXT_TOO_LONG = "agent_text_too_long"
AGENT_INVALID_CONFIG = "agent_invalid_config"
AGENT_UNSUPPORTED_PROVIDER = "agent_unsupported_provider"
AGENT_PROVIDER_TIMEOUT = "agent_provider_timeout"
AGENT_PROVIDER_HTTP_ERROR = "agent_provider_http_error"
AGENT_PROVIDER_BAD_RESPONSE = "agent_provider_bad_response"
AGENT_PROVIDER_EMPTY_RESPONSE = "agent_provider_empty_response"
AGENT_UNSUPPORTED_FEATURE = "agent_unsupported_feature"
