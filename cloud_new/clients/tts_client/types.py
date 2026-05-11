from __future__ import annotations

from dataclasses import dataclass, field
from typing import Any


@dataclass(frozen=True)
class TtsVoiceConfig:
    voice_id: str | None = None
    speaker: str | None = None
    language: str | None = "zh"
    speed: float | None = None
    pitch: float | None = None
    volume: float | None = None
    emotion: str | None = None
    style: str | None = None
    prompt_audio_bytes: bytes | None = None
    prompt_text: str | None = None
    voice_description: str | None = None


@dataclass(frozen=True)
class TtsOutputConfig:
    mode: str = "bytes"
    output_dir: str | None = None
    preferred_format: str | None = "wav"


@dataclass(frozen=True)
class TtsRequestMetadata:
    session_id: str | None = None
    turn_id: str | None = None
    user_id: str | None = None
    device_id: str | None = None
    text_len: int | None = None


@dataclass(frozen=True)
class TtsRequest:
    text: str
    voice: TtsVoiceConfig = field(default_factory=TtsVoiceConfig)
    output: TtsOutputConfig = field(default_factory=TtsOutputConfig)
    trace_id: str | None = None
    metadata: TtsRequestMetadata = field(default_factory=TtsRequestMetadata)


@dataclass(frozen=True)
class TtsAudioRef:
    bytes_data: bytes | None = None
    path: str | None = None
    format: str | None = None
    mime_type: str | None = None
    sample_rate: int | None = None
    channels: int | None = None
    bit_depth: int | None = None
    duration_ms: int | None = None


@dataclass(frozen=True)
class TtsTiming:
    started_at_ms: int
    ended_at_ms: int
    latency_ms: int
    provider_latency_ms: int | None = None


@dataclass(frozen=True)
class TtsProviderInfo:
    provider: str
    model: str | None = None
    voice_id: str | None = None
    request_id: str | None = None
    raw: dict[str, Any] = field(default_factory=dict)


@dataclass(frozen=True)
class TtsResult:
    audio: TtsAudioRef
    timing: TtsTiming
    provider_info: TtsProviderInfo
