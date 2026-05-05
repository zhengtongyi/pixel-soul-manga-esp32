from __future__ import annotations

import threading
import time
from typing import Any
from uuid import uuid4

from .device_session import DeviceSession
from .types import SessionAudioRequest, SessionTextRequest, error_envelope


class SessionManager:
    def __init__(
        self,
        agent_client: Any,
        *,
        asr_client: Any = None,
        tts_client: Any = None,
        idle_ttl_seconds: int = 900,
        lock_timeout_seconds: float = 0.0,
    ):
        self.agent_client = agent_client
        self.asr_client = asr_client
        self.tts_client = tts_client
        self.idle_ttl_seconds = idle_ttl_seconds
        self.lock_timeout_seconds = lock_timeout_seconds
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

        session_id = request.session_id or str(uuid4())
        self.cancel_device(request.device_id)
        device_session = self._get_or_create_device_session(request.device_id)
        return device_session.run_audio(request, session_id, trace_id)

    def handle_audio_streaming(self, request: SessionAudioRequest) -> dict[str, Any]:
        trace_id = str(uuid4())
        error = self._validate_audio_request(request)
        if error:
            return error_envelope("INVALID_REQUEST", error, trace_id)

        session_id = request.session_id or str(uuid4())
        self.cancel_device(request.device_id)
        device_session = self._get_or_create_device_session(request.device_id)
        return device_session.run_audio_streaming(request, session_id, trace_id)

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
                    lock_timeout_seconds=self.lock_timeout_seconds,
                )
                self._device_sessions[device_id] = device_session
        return device_session

    @staticmethod
    def _validate_request(request: SessionTextRequest) -> str | None:
        required = {
            "task": request.task,
            "workspace": request.workspace,
            "user_id": request.user_id,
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
            "user_id": request.user_id,
            "device_id": request.device_id,
        }
        for name, value in required.items():
            if not isinstance(value, str) or not value.strip():
                return f"{name} is required"
        return None
