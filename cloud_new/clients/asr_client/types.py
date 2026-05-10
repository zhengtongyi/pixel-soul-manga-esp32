from __future__ import annotations

from dataclasses import dataclass
from typing import Any


@dataclass(frozen=True)
class AsrAudioMetadata:
    audio_format: str
    sample_rate: int
    channels: int
    bits_per_sample: int
    duration_ms: int | None = None
    bytes_len: int | None = None
    language: str = "zh-CN"


@dataclass(frozen=True)
class AsrRequest:
    metadata: AsrAudioMetadata
    audio_path: str | None = None
    audio_bytes: bytes | None = None
    trace_id: str | None = None


@dataclass(frozen=True)
class AsrTiming:
    started_at_ms: int
    ended_at_ms: int
    latency_ms: int
    provider_latency_ms: int | None = None


@dataclass(frozen=True)
class AsrSegment:
    text: str
    start_ms: int | None = None
    end_ms: int | None = None
    confidence: float | None = None


@dataclass(frozen=True)
class AsrProviderInfo:
    provider: str
    model: str | None = None
    request_id: str | None = None
    raw: dict[str, Any] | None = None


@dataclass(frozen=True)
class AsrResult:
    transcript: str
    segments: list[AsrSegment]
    confidence: float | None
    timing: AsrTiming
    provider_info: AsrProviderInfo

