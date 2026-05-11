from __future__ import annotations

import threading
import time
import tempfile
from pathlib import Path
from typing import Any
from uuid import uuid4

try:
    from audio import normalize_to_pcm_s16le
except ModuleNotFoundError:
    from cloud.audio import normalize_to_pcm_s16le

from .device_session import DeviceSession
from .events import EventSink, NoopEventSink
from .types import (
    CloudPipelineState,
    SessionAudioRequest,
    SessionEndRequest,
    SessionEventRequest,
    SessionStartRequest,
    SessionStatusRequest,
    SessionTextRequest,
    error_envelope,
    success_envelope,
)


class SessionManager:
    def __init__(
        self,
        agent_client: Any,
        *,
        asr_client: Any = None,
        tts_client: Any = None,
        event_sink: EventSink | None = None,
        idle_ttl_seconds: int = 900,
        lock_timeout_seconds: float = 0.0,
    ):
        self.agent_client = agent_client
        self.asr_client = asr_client
        self.tts_client = tts_client
        self.event_sink = event_sink or NoopEventSink()
        self.idle_ttl_seconds = idle_ttl_seconds
        self.lock_timeout_seconds = lock_timeout_seconds
        self.warmup_ttl_seconds = 45.0
        self._warmup_at: dict[str, float] = {}
        self._device_sessions: dict[str, DeviceSession] = {}
        self._lock = threading.Lock()

    # ── entry points ───────────────────────────────────────────

    def handle_text(self, request: SessionTextRequest) -> dict[str, Any]:
        trace_id = str(uuid4())
        error = self._validate_request(request)
        if error:
            return error_envelope("INVALID_REQUEST", error, trace_id)

        session_id = request.session_id or str(uuid4())
        self.cancel_device(request.device_id)
        device_session = self._get_or_create_device_session(request.device_id)
        return device_session.run_text(request, session_id, trace_id)

    def handle_audio(self, request: SessionAudioRequest) -> dict[str, Any]:
        trace_id = str(uuid4())
        error = self._validate_audio_request(request)
        if error:
            return error_envelope("INVALID_REQUEST", error, trace_id)

        device_session = self._get_or_create_device_session(request.device_id)
        if device_session.active_session_id:
            error = self._validate_active_audio_request(device_session, request)
            if error:
                return error_envelope(error[0], error[1], trace_id, retryable=error[0] == "DEVICE_BUSY")
            return device_session.run_audio_streaming(request, request.session_id or device_session.active_session_id, trace_id)

        session_id = request.session_id or str(uuid4())
        self.cancel_device(request.device_id)
        return device_session.run_audio(request, session_id, trace_id)

    def handle_audio_streaming(self, request: SessionAudioRequest) -> dict[str, Any]:
        trace_id = str(uuid4())
        error = self._validate_audio_request(request)
        if error:
            return error_envelope("INVALID_REQUEST", error, trace_id)

        session_id = request.session_id or str(uuid4())
        device_session = self._get_or_create_device_session(request.device_id)
        if not device_session.active_session_id:
            device_session.active_session_id = session_id
        return device_session.run_audio_streaming(request, session_id, trace_id)

    def start_session(self, request: SessionStartRequest) -> dict[str, Any]:
        trace_id = str(uuid4())
        if not isinstance(request.device_id, str) or not request.device_id.strip():
            return error_envelope("INVALID_REQUEST", "device_id is required", trace_id)
        device_session = self._get_or_create_device_session(request.device_id)
        data = device_session.start(device_session.active_session_id or str(uuid4()))
        data["request_id"] = request.request_id
        return success_envelope(data, trace_id)

    def end_session(self, request: SessionEndRequest) -> dict[str, Any]:
        trace_id = str(uuid4())
        if not isinstance(request.device_id, str) or not request.device_id.strip():
            return error_envelope("INVALID_REQUEST", "device_id is required", trace_id)
        if not isinstance(request.session_id, str) or not request.session_id.strip():
            return error_envelope("INVALID_REQUEST", "session_id is required", trace_id)
        device_session = self._get_or_create_device_session(request.device_id)
        result = device_session.close(request.session_id, reason=request.reason)
        if not result.get("ok"):
            return error_envelope(str(result.get("phase") or "SESSION_NOT_FOUND").upper(), str(result.get("message") or ""), trace_id)
        return success_envelope(result, trace_id)

    def handle_event(self, request: SessionEventRequest) -> dict[str, Any]:
        trace_id = str(uuid4())
        if not isinstance(request.device_id, str) or not request.device_id.strip():
            return error_envelope("INVALID_REQUEST", "device_id is required", trace_id)
        if not isinstance(request.event_type, str) or not request.event_type.strip():
            return error_envelope("INVALID_REQUEST", "event_type is required", trace_id)
        device_session = self._get_or_create_device_session(request.device_id)
        result = device_session.handle_event(
            request.event_type,
            session_id=request.session_id,
            turn_id=request.turn_id,
            metadata=request.metadata,
        )
        if not result.get("ok"):
            return error_envelope(str(result.get("phase") or "INVALID_REQUEST").upper(), str(result.get("message") or ""), trace_id)
        return success_envelope(result, trace_id)

    def get_status(self, request: SessionStatusRequest) -> dict[str, Any]:
        trace_id = str(uuid4())
        if not isinstance(request.device_id, str) or not request.device_id.strip():
            return error_envelope("INVALID_REQUEST", "device_id is required", trace_id)
        with self._lock:
            device_session = self._device_sessions.get(request.device_id)
        if device_session is None:
            return success_envelope({
                "device_id": request.device_id,
                "session_id": None,
                "turn_id": None,
                "state": CloudPipelineState.IDLE,
                "cloud_state": CloudPipelineState.IDLE,
                "device_state_hint": None,
                "ws_connected": self.event_sink.is_connected(request.device_id),
            }, trace_id)
        return success_envelope(device_session.get_status(), trace_id)

    # ── device control ─────────────────────────────────────────

    def cancel_device(self, device_id: str) -> bool:
        with self._lock:
            device_session = self._device_sessions.get(device_id)
        if device_session is None:
            return False
        device_session.cancel()
        return True

    def device_status(self, device_id: str) -> str:
        with self._lock:
            device_session = self._device_sessions.get(device_id)
        if device_session is None:
            return "unknown"
        return device_session.status

    def warmup_device(self, device_id: str, *, force: bool = False, session_id: str | None = None) -> dict[str, Any]:
        now = time.monotonic()
        with self._lock:
            last_warmup = self._warmup_at.get(device_id)
            if not force and last_warmup is not None and now - last_warmup < self.warmup_ttl_seconds:
                return {"ok": True, "skipped": True, "reason": "warmup_window"}
            self._warmup_at[device_id] = now

        active = self._get_or_create_device_session(device_id)
        effective_session_id = session_id or active.active_session_id or f"warmup-{uuid4().hex}"
        agent_session_key = active._ensure_agent_session_key(effective_session_id)

        t0 = time.monotonic()
        try:
            agent_result = self.agent_client.run(
                "请用不超过6个汉字回复唤醒问候",
                "",
                mode="session",
                device_id=device_id,
                session_id=effective_session_id,
                agent_session_key=agent_session_key,
                metadata={
                    "source": "warmup",
                    "turn_type": "cold_start_warmup",
                    "memory_write_allowed": False,
                    "tool_call_allowed": False,
                },
                timeout_ms=120000,
            )
            text = str(getattr(agent_result, "summary", "") or "我在。")
            if self.tts_client is None:
                return {"ok": True, "skipped": True, "reason": "missing_tts_client"}
            tts_result = self.tts_client.synthesize(text, timeout_ms=120000, metadata={"source": "warmup"})
            output_dir = Path(tempfile.gettempdir()) / "pixel-soul-cloud" / "warmup"
            normalized = normalize_to_pcm_s16le(
                tts_result.audio_url,
                output_dir / f"warmup_{device_id}_{uuid4().hex}.pcm",
                original_output_path=output_dir / f"warmup_{device_id}_{uuid4().hex}.wav",
            )
            return {
                "ok": True,
                "skipped": False,
                "timing_ms": (time.monotonic() - t0) * 1000,
                "bytes": normalized.bytes,
                "duration_ms": normalized.duration_ms,
                "text": text,
                "pcm_path": str(normalized.pcm_path),
                "tts_original_path": str(normalized.original_path),
                "agent_session_key": agent_session_key,
            }
        except Exception as exc:
            return {"ok": False, "skipped": False, "error": str(exc)}

    # ── cleanup ────────────────────────────────────────────────

    def cleanup_idle(self) -> int:
        now = time.monotonic()
        removed = 0
        with self._lock:
            idle_devices = [
                device_id
                for device_id, device_session in self._device_sessions.items()
                if now - device_session.last_active_at > self.idle_ttl_seconds
            ]
            for device_id in idle_devices:
                del self._device_sessions[device_id]
                removed += 1
        return removed

    # ── internal ───────────────────────────────────────────────

    def _get_or_create_device_session(self, device_id: str) -> DeviceSession:
        with self._lock:
            device_session = self._device_sessions.get(device_id)
            if device_session is None:
                device_session = DeviceSession(
                    device_id,
                    self.agent_client,
                    asr_client=self.asr_client,
                    tts_client=self.tts_client,
                    event_sink=self.event_sink,
                    lock_timeout_seconds=self.lock_timeout_seconds,
                )
                self._device_sessions[device_id] = device_session
        return device_session

    @staticmethod
    def _validate_request(request: SessionTextRequest) -> str | None:
        required = {
            "task": request.task,
            "workspace": request.workspace,
            "device_id": request.device_id,
        }
        for name, value in required.items():
            if not isinstance(value, str) or not value.strip():
                return f"{name} is required"
        return None

    @staticmethod
    def _validate_audio_request(request: SessionAudioRequest) -> str | None:
        if not isinstance(request.audio_ref, str) or not request.audio_ref.strip():
            return "audio_ref is required"
        required = {
            "workspace": request.workspace,
            "device_id": request.device_id,
        }
        for name, value in required.items():
            if not isinstance(value, str) or not value.strip():
                return f"{name} is required"
        return None

    @staticmethod
    def _validate_active_audio_request(device_session: DeviceSession, request: SessionAudioRequest) -> tuple[str, str] | None:
        if not request.session_id:
            return ("INVALID_REQUEST", "session_id is required")
        if request.session_id != device_session.active_session_id:
            return ("SESSION_NOT_FOUND", "session_id is not active")
        if device_session.state in ("transcribing", "thinking", "synthesizing"):
            return ("DEVICE_BUSY", f"device is busy: {request.device_id}")
        return None
