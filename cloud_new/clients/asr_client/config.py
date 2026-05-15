from __future__ import annotations

import json
import os
import re
from pathlib import Path
from typing import Any

from .errors import ASR_INVALID_CONFIG, AsrInputError
from .factory import AsrClientConfig


CONFIG_ENV = "PIXEL_SOUL_ASR_CONFIG"
CONFIG_NAME = "asr_client.config.json"
EXAMPLE_CONFIG_NAME = "asr_client.config.example.json"


def load_asr_client_config(path: str | Path | None = None) -> AsrClientConfig:
    config_path = _resolve_config_path(path)
    payload = _load_json(config_path)
    if not isinstance(payload, dict):
        raise AsrInputError(ASR_INVALID_CONFIG, "ASR config must be a JSON object", provider="config")

    provider = str(payload.get("default_provider") or "qwen3_local").strip()
    providers = payload.get("providers") or {}
    if not isinstance(providers, dict):
        raise AsrInputError(ASR_INVALID_CONFIG, "ASR config providers must be an object", provider="config")

    provider_payload = providers.get(provider) or {}
    if not isinstance(provider_payload, dict):
        raise AsrInputError(ASR_INVALID_CONFIG, f"ASR provider config must be an object: {provider}", provider=provider)

    return AsrClientConfig(
        provider=provider,
        model=_optional_str(provider_payload.get("model")),
        model_path=_normalize_local_path(_optional_str(provider_payload.get("model_path"))),
        language=_optional_str(provider_payload.get("language")),
        device_map=_optional_str(provider_payload.get("device_map")),
        dtype=_optional_str(provider_payload.get("dtype")),
        max_new_tokens=_optional_int(provider_payload.get("max_new_tokens")),
        max_queue_size=_optional_int(provider_payload.get("max_queue_size")),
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
        raise AsrInputError(ASR_INVALID_CONFIG, f"ASR config file not found: {path}", provider="config")
    try:
        return json.loads(path.read_text(encoding="utf-8"))
    except json.JSONDecodeError as exc:
        raise AsrInputError(
            ASR_INVALID_CONFIG,
            f"ASR config is not valid JSON: {path}",
            provider="config",
            raw={"error": str(exc)},
        ) from exc


def _optional_str(value: Any) -> str | None:
    if value is None:
        return None
    return str(value)


def _normalize_local_path(value: str | None) -> str | None:
    if value is None or os.name != "posix":
        return value
    match = re.match(r"^([A-Za-z]):[\\/](.*)$", value)
    if match is None:
        return value
    drive = match.group(1).lower()
    rest = match.group(2).replace("\\", "/")
    return f"/mnt/{drive}/{rest}"


def _optional_int(value: Any) -> int | None:
    if value is None:
        return None
    try:
        return int(value)
    except (TypeError, ValueError) as exc:
        raise AsrInputError(ASR_INVALID_CONFIG, f"ASR config integer field is invalid: {value}", provider="config") from exc
