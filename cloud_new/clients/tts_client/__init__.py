from __future__ import annotations

from .audio_normalizer import NormalizedAudio, normalize_tts_audio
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
from .config import load_tts_client_config
from .errors import (
    TTS_CLIENT_CLOSED,
    TTS_INPUT_EMPTY,
    TTS_INVALID_CONFIG,
    TTS_OUTPUT_EMPTY,
    TTS_PROVIDER_BUSY,
    TTS_PROVIDER_ERROR,
    TTS_TEXT_TOO_LONG,
    TTS_TIMEOUT,
    TTS_UNSUPPORTED_PROVIDER,
    TtsError,
    TtsInputError,
    TtsProviderError,
    TtsTimeoutError,
)
from .factory import TtsClientConfig, create_tts_client, create_tts_client_from_config_file
from .types import (
    TtsAudioRef,
    TtsOutputConfig,
    TtsProviderInfo,
    TtsRequest,
    TtsRequestMetadata,
    TtsResult,
    TtsTiming,
    TtsVoiceConfig,
)

__all__ = [
    "TTS_CLIENT_CLOSED",
    "TTS_INPUT_EMPTY",
    "TTS_INVALID_CONFIG",
    "TTS_OUTPUT_EMPTY",
    "TTS_PROVIDER_BUSY",
    "TTS_PROVIDER_ERROR",
    "TTS_TEXT_TOO_LONG",
    "TTS_TIMEOUT",
    "TTS_UNSUPPORTED_PROVIDER",
    "FunCosyVoice3GradioTtsClient",
    "FunCosyVoice3GradioTtsConfig",
    "FunCosyVoice3VoicePreset",
    "GptSovitsApiTtsClient",
    "GptSovitsApiTtsConfig",
    "GptSovitsVoicePreset",
    "NormalizedAudio",
    "TtsAudioRef",
    "TtsClient",
    "TtsClientConfig",
    "TtsError",
    "TtsInputError",
    "TtsOutputConfig",
    "TtsProviderError",
    "TtsProviderInfo",
    "TtsRequest",
    "TtsRequestMetadata",
    "TtsResult",
    "TtsTimeoutError",
    "TtsTiming",
    "TtsVoiceConfig",
    "VoxCpm2TtsClient",
    "VoxCpm2TtsConfig",
    "VoxCpm2VoicePreset",
    "create_tts_client",
    "create_tts_client_from_config_file",
    "load_tts_client_config",
    "normalize_tts_audio",
]
