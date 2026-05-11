from __future__ import annotations

from dataclasses import dataclass
from pathlib import Path

from .base import AsrClient
from .errors import ASR_UNSUPPORTED_PROVIDER, AsrInputError
from .client_qwen3_local import Qwen3LocalAsrClient, Qwen3LocalAsrConfig


@dataclass(frozen=True)
class AsrClientConfig:
    provider: str = "qwen3_local"
    model: str | None = None
    model_path: str | None = None
    language: str | None = None
    device_map: str | None = None
    dtype: str | None = None
    max_new_tokens: int | None = None
    max_queue_size: int | None = None


def create_asr_client(config: AsrClientConfig | None = None) -> AsrClient:
    config = config or AsrClientConfig()
    provider = config.provider.strip().lower()
    if provider in {"qwen3_local", "qwen3-local", "local_qwen3", "local-qwen3-asr", "qwen3-asr-local"}:
        default_config = Qwen3LocalAsrConfig()
        return Qwen3LocalAsrClient(
            Qwen3LocalAsrConfig(
                model_path=config.model_path or config.model,
                device_map=config.device_map or default_config.device_map,
                dtype=config.dtype or default_config.dtype,
                language=config.language,
                max_new_tokens=config.max_new_tokens or default_config.max_new_tokens,
                max_queue_size=config.max_queue_size or default_config.max_queue_size,
            )
        )
    raise AsrInputError(
        ASR_UNSUPPORTED_PROVIDER,
        f"unsupported ASR provider: {config.provider}",
        provider=config.provider,
    )


def create_asr_client_from_config_file(path: str | Path | None = None) -> AsrClient:
    from .config import load_asr_client_config

    return create_asr_client(load_asr_client_config(path))
