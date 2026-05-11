from __future__ import annotations

from dataclasses import asdict, dataclass, is_dataclass
from typing import Any


class SessionState:
    IDLE = "idle"
    LISTENING = "listening"
    TRANSCRIBING = "transcribing"
    THINKING = "thinking"
    SYNTHESIZING = "synthesizing"
    CANCELLING = "cancelling"
    ERROR = "error"


class CloudPipelineState:
    IDLE = "idle"
    TRANSCRIBING = "transcribing"
    THINKING = "thinking"
    SYNTHESIZING = "synthesizing"
    CANCELLING = "cancelling"
    ERROR = "error"


class DeviceStateHint:
    LISTENING = "listening"


class DeviceEventType:
    PLAYBACK_DONE = "playback_done"
    LOCAL_STOP = "local_stop"
    REPEATED_WAKE = "repeated_wake"
    VOLUME_DOWN = "volume_down"
    NEGATIVE_FEEDBACK = "negative_feedback"
    SESSION_TIMEOUT = "session_timeout"
    WS_CONNECTED = "ws_connected"
    WS_DISCONNECTED = "ws_disconnected"


@dataclass(frozen=True)
class SessionTextRequest:
    task: str
    workspace: str
    user_id: str
    device_id: str
    session_id: str | None = None
    model: str | None = None
    metadata: dict[str, Any] | None = None
    timeout_ms: int | None = None


@dataclass(frozen=True)
class SessionTextData:
    session_id: str
    status: str
    summary: str
    artifacts: list[Any]
    logs_ref: str | None
    timing_ms: dict[str, Any] | None = None


@dataclass(frozen=True)
class SessionAudioRequest:
    audio_ref: str
    task: str | None = None
    workspace: str = ""
    user_id: str = ""
    device_id: str = ""
    session_id: str | None = None
    model: str | None = None
    metadata: dict[str, Any] | None = None
    timeout_ms: int | None = None


@dataclass(frozen=True)
class SessionStartRequest:
    device_id: str
    request_id: str | None = None
    client_time_ms: int | None = None
    metadata: dict[str, Any] | None = None


@dataclass(frozen=True)
class SessionEventRequest:
    device_id: str
    session_id: str | None
    turn_id: str | None
    event_type: str
    client_time_ms: int | None = None
    metadata: dict[str, Any] | None = None


@dataclass(frozen=True)
class SessionEndRequest:
    device_id: str
    session_id: str
    reason: str = "client_end"


@dataclass(frozen=True)
class SessionStatusRequest:
    device_id: str


@dataclass(frozen=True)
class SessionAudioData:
    session_id: str
    status: str
    asr_text: str
    agent_summary: str
    reply_text: str
    tts_audio_url: str
    tts_format: str
    asr_details: dict[str, Any] | None = None
    timing_ms: dict[str, Any] | None = None
    tts_chunks: list[dict[str, Any]] | None = None
    reply_transform: dict[str, Any] | None = None
    turn_id: str | None = None
    state: str | None = None
    cloud_state: str | None = None
    device_state_hint: str | None = None
    agent_session_key: str | None = None
    session_events: list[dict[str, Any]] | None = None


def success_envelope(data: Any, trace_id: str) -> dict[str, Any]:
    if is_dataclass(data):
        payload = asdict(data)
    else:
        payload = data
    return {
        "ok": True,
        "data": payload,
        "error": None,
        "trace_id": trace_id,
    }


def error_envelope(code: str, message: str, trace_id: str, *, retryable: bool = False) -> dict[str, Any]:
    return {
        "ok": False,
        "data": None,
        "error": {
            "code": code,
            "message": message,
            "retryable": retryable,
        },
        "trace_id": trace_id,
    }
