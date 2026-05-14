from __future__ import annotations

import json
import os
from pathlib import Path
from typing import Any

from .errors import AGENT_INVALID_CONFIG, AgentInputError
from .factory import AgentClientConfig


CONFIG_ENV = "PIXEL_SOUL_AGENT_CONFIG"
CONFIG_NAME = "agent_client.config.json"
EXAMPLE_CONFIG_NAME = "agent_client.config.example.json"


def load_agent_client_config(path: str | Path | None = None) -> AgentClientConfig:
    config_path = _resolve_config_path(path)
    payload = _load_json(config_path)
    if not isinstance(payload, dict):
        raise AgentInputError(AGENT_INVALID_CONFIG, "Agent config must be a JSON object", provider="config")

    provider = str(payload.get("default_provider") or "openai_chat").strip()
    providers = payload.get("providers") or {}
    if not isinstance(providers, dict):
        raise AgentInputError(AGENT_INVALID_CONFIG, "Agent config providers must be an object", provider="config")
    if provider not in providers:
        raise AgentInputError(AGENT_INVALID_CONFIG, f"Agent default provider is not configured: {provider}", provider="config")

    provider_payload = providers.get(provider) or {}
    if not isinstance(provider_payload, dict):
        raise AgentInputError(AGENT_INVALID_CONFIG, f"Agent provider config must be an object: {provider}", provider=provider)

    hermes_payload = provider_payload.get("hermes") or {}
    if hermes_payload is not None and not isinstance(hermes_payload, dict):
        raise AgentInputError(AGENT_INVALID_CONFIG, f"Agent hermes config must be an object: {provider}", provider=provider)

    return AgentClientConfig(
        provider=provider,
        url=_optional_str(provider_payload.get("url")),
        model=_optional_str(provider_payload.get("model")),
        api_key_env=_optional_str(provider_payload.get("api_key_env")),
        session_header=_optional_str(provider_payload.get("session_header")),
        max_text_chars=_optional_int(provider_payload.get("max_text_chars")),
        timeout_s=_optional_float(provider_payload.get("timeout_s")),
        streaming=_optional_bool(provider_payload.get("streaming")),
        hermes_profile=_optional_str(hermes_payload.get("profile")) if isinstance(hermes_payload, dict) else None,
        hermes_port=_optional_int(hermes_payload.get("port")) if isinstance(hermes_payload, dict) else None,
    )


def _resolve_config_path(path: str | Path | None) -> Path:
    if path is not None:
        return Path(path)

    env_path = os.environ.get(CONFIG_ENV)
    if env_path:
        return Path(env_path)

    package_dir = Path(__file__).resolve().parent
    config_path = package_dir / CONFIG_NAME
    if config_path.exists():
        return config_path
    return package_dir / EXAMPLE_CONFIG_NAME


def _load_json(path: Path) -> Any:
    if not path.is_file():
        raise AgentInputError(AGENT_INVALID_CONFIG, f"Agent config file not found: {path}", provider="config")
    try:
        return json.loads(path.read_text(encoding="utf-8"))
    except json.JSONDecodeError as exc:
        raise AgentInputError(
            AGENT_INVALID_CONFIG,
            f"Agent config is not valid JSON: {path}",
            provider="config",
            raw={"error": str(exc)},
        ) from exc


def _optional_str(value: Any) -> str | None:
    if value is None:
        return None
    return str(value)


def _optional_int(value: Any) -> int | None:
    if value is None:
        return None
    try:
        return int(value)
    except (TypeError, ValueError) as exc:
        raise AgentInputError(AGENT_INVALID_CONFIG, f"Agent config integer field is invalid: {value}", provider="config") from exc


def _optional_float(value: Any) -> float | None:
    if value is None:
        return None
    try:
        return float(value)
    except (TypeError, ValueError) as exc:
        raise AgentInputError(AGENT_INVALID_CONFIG, f"Agent config float field is invalid: {value}", provider="config") from exc


def _optional_bool(value: Any) -> bool | None:
    if value is None:
        return None
    if isinstance(value, bool):
        return value
    if isinstance(value, str):
        normalized = value.strip().lower()
        if normalized in {"true", "1", "yes", "y"}:
            return True
        if normalized in {"false", "0", "no", "n"}:
            return False
    if isinstance(value, (int, float)):
        return bool(value)
    raise AgentInputError(AGENT_INVALID_CONFIG, f"Agent config bool field is invalid: {value}", provider="config")
