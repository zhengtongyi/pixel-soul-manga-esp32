from __future__ import annotations

from dataclasses import dataclass, field
from pathlib import Path
from typing import Union

from .base import TtsClient
from .client_fun_cosyvoice3_gradio import (
    FunCosyVoice3GradioTtsClient,
    FunCosyVoice3GradioTtsConfig,
    FunCosyVoice3VoicePreset,
)
from .client_gpt_sovits_api import (
    GptSovitsApiTtsClient,
    GptSovitsApiTtsConfig,
    GptSovitsVoicePreset,
)
from .client_voxcpm2 import VoxCpm2TtsClient, VoxCpm2TtsConfig, VoxCpm2VoicePreset
from .errors import TTS_UNSUPPORTED_PROVIDER, TtsInputError

TtsVoicePreset = Union[FunCosyVoice3VoicePreset, GptSovitsVoicePreset, VoxCpm2VoicePreset]


@dataclass(frozen=True)
class TtsClientConfig:
    provider: str = "voxcpm2"
    url: str | None = None
    default_voice_id: str | None = None
    seed: int | None = None
    max_text_chars: int | None = None
    max_queue_size: int | None = None
    timeout_s: float | None = None
    voices: dict[str, TtsVoicePreset] = field(default_factory=dict)
    mcp_tool_name: str | None = None
    default_format: str | None = None
    control_instruction: str | None = None
    use_prompt_text: bool | None = None
    cfg_value: float | None = None
    do_normalize: bool | None = None
    denoise: bool | None = None
    upload_files: bool | None = None
    min_prompt_sample_rate: int | None = None
    gpt_path: str | None = None
    sovits_path: str | None = None
    model_version: str | None = None
    default_text_language: str | None = None
    top_k: int | None = None
    top_p: float | None = None
    temperature: float | None = None
    speed: float | None = None
    cut_punc: str | None = None
    sample_steps: int | None = None
    if_sr: bool | None = None


def create_tts_client(config: TtsClientConfig | None = None) -> TtsClient:
    config = config or TtsClientConfig()
    provider = config.provider.strip().lower()
    if provider in {"voxcpm2", "voxcpm2_mcp", "modelscope-voxcpm2-demo", "modelscope_voxcpm2_demo"}:
        default_config = VoxCpm2TtsConfig()
        return VoxCpm2TtsClient(
            VoxCpm2TtsConfig(
                base_url=config.url or default_config.base_url,
                default_voice_id=config.default_voice_id,
                mcp_tool_name=config.mcp_tool_name or default_config.mcp_tool_name,
                default_format=config.default_format or default_config.default_format,
                control_instruction=config.control_instruction if config.control_instruction is not None else default_config.control_instruction,
                use_prompt_text=config.use_prompt_text if config.use_prompt_text is not None else default_config.use_prompt_text,
                cfg_value=config.cfg_value if config.cfg_value is not None else default_config.cfg_value,
                do_normalize=config.do_normalize if config.do_normalize is not None else default_config.do_normalize,
                denoise=config.denoise if config.denoise is not None else default_config.denoise,
                upload_files=config.upload_files if config.upload_files is not None else default_config.upload_files,
                min_prompt_sample_rate=config.min_prompt_sample_rate,
                max_text_chars=config.max_text_chars if config.max_text_chars is not None else default_config.max_text_chars,
                max_queue_size=config.max_queue_size or default_config.max_queue_size,
                timeout_s=config.timeout_s or default_config.timeout_s,
                voices={key: value for key, value in config.voices.items() if isinstance(value, VoxCpm2VoicePreset)},
            )
        )
    if provider in {"gpt_sovits_api", "gpt-sovits-api", "gpt_sovits", "gpt-sovits"}:
        default_config = GptSovitsApiTtsConfig(
            base_url=config.url or GptSovitsApiTtsConfig.base_url,
            default_voice_id=config.default_voice_id,
            voices={key: value for key, value in config.voices.items() if isinstance(value, GptSovitsVoicePreset)},
        )
        return GptSovitsApiTtsClient(
            GptSovitsApiTtsConfig(
                base_url=config.url or default_config.base_url,
                gpt_path=config.gpt_path or default_config.gpt_path,
                sovits_path=config.sovits_path or default_config.sovits_path,
                model_version=config.model_version or default_config.model_version,
                default_voice_id=config.default_voice_id or default_config.default_voice_id,
                default_text_language=config.default_text_language or default_config.default_text_language,
                top_k=config.top_k if config.top_k is not None else default_config.top_k,
                top_p=config.top_p if config.top_p is not None else default_config.top_p,
                temperature=config.temperature if config.temperature is not None else default_config.temperature,
                speed=config.speed if config.speed is not None else default_config.speed,
                cut_punc=config.cut_punc if config.cut_punc is not None else default_config.cut_punc,
                sample_steps=config.sample_steps if config.sample_steps is not None else default_config.sample_steps,
                if_sr=config.if_sr if config.if_sr is not None else default_config.if_sr,
                default_format=config.default_format or default_config.default_format,
                max_text_chars=config.max_text_chars if config.max_text_chars is not None else default_config.max_text_chars,
                max_queue_size=config.max_queue_size or default_config.max_queue_size,
                timeout_s=config.timeout_s or default_config.timeout_s,
                voices=default_config.voices,
            )
        )
    if provider in {"fun_cosyvoice3_gradio", "fun-cosyvoice3-gradio", "cosyvoice3_gradio", "cosyvoice3-gradio"}:
        default_config = FunCosyVoice3GradioTtsConfig(
            url=config.url or "",
            default_voice_id=config.default_voice_id or "",
            voices={key: value for key, value in config.voices.items() if isinstance(value, FunCosyVoice3VoicePreset)},
        )
        return FunCosyVoice3GradioTtsClient(
            FunCosyVoice3GradioTtsConfig(
                url=config.url or default_config.url,
                default_voice_id=config.default_voice_id or default_config.default_voice_id,
                seed=config.seed if config.seed is not None else default_config.seed,
                max_text_chars=config.max_text_chars if config.max_text_chars is not None else default_config.max_text_chars,
                max_queue_size=config.max_queue_size or default_config.max_queue_size,
                timeout_s=config.timeout_s or default_config.timeout_s,
                voices=default_config.voices,
            )
        )
    raise TtsInputError(
        TTS_UNSUPPORTED_PROVIDER,
        f"unsupported TTS provider: {config.provider}",
        provider=config.provider,
    )


def create_tts_client_from_config_file(path: str | Path | None = None) -> TtsClient:
    from .config import load_tts_client_config

    return create_tts_client(load_tts_client_config(path))
