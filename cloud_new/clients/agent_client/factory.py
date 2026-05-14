from __future__ import annotations

from dataclasses import dataclass
from pathlib import Path

from .base import AgentClient
from .client_mock import MockAgentClient, MockAgentConfig
from .client_openai_chat import OpenAIChatAgentClient, OpenAIChatAgentConfig
from .errors import AGENT_UNSUPPORTED_PROVIDER, AgentInputError


@dataclass(frozen=True)
class AgentClientConfig:
    provider: str = "openai_chat"
    url: str | None = None
    model: str | None = None
    api_key_env: str | None = None
    session_header: str | None = "X-Hermes-Session-Id"
    max_text_chars: int | None = None
    timeout_s: float | None = None
    streaming: bool | None = None
    hermes_profile: str | None = None
    hermes_port: int | None = None


def create_agent_client(config: AgentClientConfig | None = None) -> AgentClient:
    config = config or AgentClientConfig()
    provider = config.provider.strip().lower()
    if provider in {"openai_chat", "openai-chat", "hermes", "hermes_openai_chat", "hermes-openai-chat"}:
        default_config = OpenAIChatAgentConfig()
        return OpenAIChatAgentClient(
            OpenAIChatAgentConfig(
                base_url=config.url if config.url is not None else default_config.base_url,
                model=config.model if config.model is not None else default_config.model,
                api_key_env=config.api_key_env if config.api_key_env is not None else default_config.api_key_env,
                session_header=config.session_header if config.session_header is not None else default_config.session_header,
                max_text_chars=config.max_text_chars if config.max_text_chars is not None else default_config.max_text_chars,
                timeout_s=config.timeout_s if config.timeout_s is not None else default_config.timeout_s,
                streaming=config.streaming if config.streaming is not None else default_config.streaming,
                hermes_profile=config.hermes_profile if config.hermes_profile is not None else default_config.hermes_profile,
                hermes_port=config.hermes_port if config.hermes_port is not None else default_config.hermes_port,
            )
        )
    if provider in {"mock", "mock_agent", "mock-agent"}:
        default_config = MockAgentConfig()
        return MockAgentClient(
            MockAgentConfig(
                max_text_chars=config.max_text_chars if config.max_text_chars is not None else default_config.max_text_chars,
                timeout_s=config.timeout_s if config.timeout_s is not None else default_config.timeout_s,
                streaming=config.streaming if config.streaming is not None else default_config.streaming,
            )
        )
    raise AgentInputError(
        AGENT_UNSUPPORTED_PROVIDER,
        f"unsupported Agent provider: {config.provider}",
        provider=config.provider,
    )


def create_agent_client_from_config_file(path: str | Path | None = None) -> AgentClient:
    from .config import load_agent_client_config

    return create_agent_client(load_agent_client_config(path))
