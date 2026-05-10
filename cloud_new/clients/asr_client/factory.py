from __future__ import annotations

from dataclasses import dataclass

from .base import AsrClient
from .errors import ASR_UNSUPPORTED_PROVIDER, AsrInputError
from .mock import MockAsrClient
from .provider_qwen3_gradio import Qwen3GradioAsrClient, Qwen3GradioAsrConfig
from .provider_qwen3_local import Qwen3LocalAsrClient, Qwen3LocalAsrConfig


@dataclass(frozen=True)
class AsrClientConfig:
    provider: str = "mock"
    url: str | None = None
    timeout_ms: int | None = None
    model: str | None = None
    model_path: str | None = None
    language: str | None = None
    upload_path: str | None = None
    run_path: str | None = None
    device_map: str | None = None
    dtype: str | None = None
    max_new_tokens: int | None = None
    max_queue_size: int | None = None
    mock_transcript: str = "hello"


def create_asr_client(config: AsrClientConfig | None = None) -> AsrClient:
    config = config or AsrClientConfig()
    provider = config.provider.strip().lower()
    if provider in {"mock", "mock-asr"}:
        return MockAsrClient(transcript=config.mock_transcript)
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
    if provider in {"qwen3_gradio", "qwen3-asr-demo", "qwen3_asr_demo"}:
        default_config = Qwen3GradioAsrConfig()
        return Qwen3GradioAsrClient(
            Qwen3GradioAsrConfig(
                url=config.url or default_config.url,
                timeout_ms=config.timeout_ms or default_config.timeout_ms,
                model=config.model or default_config.model,
                upload_path=config.upload_path or default_config.upload_path,
                run_path=config.run_path or default_config.run_path,
                default_language=config.language or default_config.default_language,
            )
        )
    raise AsrInputError(
        ASR_UNSUPPORTED_PROVIDER,
        f"unsupported ASR provider: {config.provider}",
        provider=config.provider,
    )
