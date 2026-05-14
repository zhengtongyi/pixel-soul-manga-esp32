from __future__ import annotations

import hashlib
import uuid
from dataclasses import dataclass


@dataclass(frozen=True)
class DeviceSessionInfo:
    device_id: str
    active_session_id: str | None
    current_turn_id: str | None


@dataclass(frozen=True)
class SessionStartRequest:
    cold_start_warmup: bool = False
    trace_id: str | None = None


@dataclass(frozen=True)
class AudioUploadInfo:
    audio_format: str
    sample_rate: int
    channels: int
    bits_per_sample: int
    actual_bytes: int | None = None
    duration_ms: int | None = None


@dataclass(frozen=True)
class AudioTurnInput:
    audio: bytes
    upload: AudioUploadInfo
    trace_id: str | None = None


def derive_agent_session_key(device_id: str, active_session_id: str) -> str:
    """派生 Cloud 内部 Agent 会话 key，不下发给设备。"""
    device_id = _require_non_empty("device_id", device_id)
    active_session_id = _require_non_empty("active_session_id", active_session_id)
    return hashlib.sha256(f"{device_id}:{active_session_id}".encode("utf-8")).hexdigest()


def new_session_id() -> str:
    return uuid.uuid4().hex


def new_turn_id() -> str:
    return uuid.uuid4().hex


def _require_non_empty(name: str, value: str) -> str:
    if not isinstance(value, str) or not value.strip():
        raise ValueError(f"{name} must be a non-empty string")
    return value
