from __future__ import annotations

import hashlib
import socket
import tempfile
import threading
import time
from dataclasses import asdict
from pathlib import Path
from typing import Any
from uuid import uuid4

try:
    from audio import normalize_to_pcm_s16le
except ModuleNotFoundError:
    from cloud.audio import normalize_to_pcm_s16le

from .events import EventSink, NoopEventSink, SessionEvent
from .intent_precheck import precheck_intent
from .sentence_segmenter import consume_complete_sentences, split_sentences
from .types import (
    CloudPipelineState,
    DeviceStateHint,
    DeviceEventType,
    SessionAudioData,
    SessionState,
    SessionTextData,
    SessionTextRequest,
    error_envelope,
    success_envelope,
)

try:
    from common.reply_text_builder import build_reply_text
except ModuleNotFoundError:
    from cloud.common.reply_text_builder import build_reply_text


class DeviceSession:
    def __init__(
        self,
        device_id: str,
        agent_client: Any,
        *,
        asr_client: Any = None,
        tts_client: Any = None,
        event_sink: EventSink | None = None,
        lock_timeout_seconds: float = 0.0,
    ):
        self.device_id = device_id
        self.agent_client = agent_client
        self.asr_client = asr_client
        self.tts_client = tts_client
        self.lock_timeout_seconds = lock_timeout_seconds
        self.created_at = time.monotonic()
        self.last_active_at = self.created_at
        self.active_session_id: str | None = None
        self.agent_session_key: str | None = None
        self.current_turn_id: str | None = None
        self.state = CloudPipelineState.IDLE
        self.device_state_hint: str | None = None
        self.status = self.state
        self.event_sink = event_sink or NoopEventSink()
        self._session_events: list[dict[str, Any]] = []
        self._lock = threading.Lock()
        self._cancel = threading.Event()

    # ── external control ───────────────────────────────────────

    def cancel(self):
        self._cancel.set()
        self.status = CloudPipelineState.CANCELLING

    def start(self, session_id: str) -> dict[str, Any]:
        repeated = bool(self.active_session_id)
        if not repeated:
            self.active_session_id = session_id
            self.agent_session_key = _agent_session_key(self.device_id, session_id)
            self.current_turn_id = None
            self._set_state(CloudPipelineState.IDLE, device_state_hint=DeviceStateHint.LISTENING)
            self._emit("session_started", data={"session_id": session_id, "agent_session_key": self.agent_session_key})
        else:
            if not self.agent_session_key and self.active_session_id:
                self.agent_session_key = _agent_session_key(self.device_id, self.active_session_id)
            self._set_state(CloudPipelineState.IDLE, device_state_hint=DeviceStateHint.LISTENING)
            self._emit("control_result", data={"event_type": DeviceEventType.REPEATED_WAKE, "reused": True})
        self.last_active_at = time.monotonic()
        return {
            "device_id": self.device_id,
            "session_id": self.active_session_id,
            "turn_id": self.current_turn_id,
            "state": self.state,
            "cloud_state": self.state,
            "device_state_hint": self.device_state_hint,
            "agent_session_key": self.agent_session_key,
            "reused": repeated,
            "ws_connected": self.event_sink.is_connected(self.device_id),
        }

    def close(self, session_id: str, *, reason: str = "client_end") -> dict[str, Any]:
        if self.active_session_id != session_id:
            return {"ok": False, "phase": "session_not_found", "message": "session_id is not active"}
        closed_session_id = self.active_session_id
        self.active_session_id = None
        self.agent_session_key = None
        self.current_turn_id = None
        self._cancel.set()
        self._set_state(CloudPipelineState.IDLE)
        self._emit("session_closed", session_id=closed_session_id, data={"reason": reason})
        self.last_active_at = time.monotonic()
        return {
            "ok": True,
            "device_id": self.device_id,
            "session_id": closed_session_id,
            "state": self.state,
            "reason": reason,
            "ws_connected": self.event_sink.is_connected(self.device_id),
        }

    def get_status(self) -> dict[str, Any]:
        return {
            "device_id": self.device_id,
            "session_id": self.active_session_id,
            "turn_id": self.current_turn_id,
            "state": self.state,
            "cloud_state": self.state,
            "device_state_hint": self.device_state_hint,
            "agent_session_key": self.agent_session_key,
            "ws_connected": self.event_sink.is_connected(self.device_id),
        }

    def handle_event(self, event_type: str, *, session_id: str | None = None, turn_id: str | None = None, metadata: dict[str, Any] | None = None) -> dict[str, Any]:
        if session_id and self.active_session_id and session_id != self.active_session_id:
            return {"ok": False, "phase": "session_not_found", "message": "session_id is not active"}
        if event_type == DeviceEventType.PLAYBACK_DONE:
            self._set_state(CloudPipelineState.IDLE, turn_id=turn_id, device_state_hint=DeviceStateHint.LISTENING)
        elif event_type in (DeviceEventType.LOCAL_STOP, DeviceEventType.SESSION_TIMEOUT):
            if self.active_session_id:
                return self.close(self.active_session_id, reason=event_type)
            self._set_state(CloudPipelineState.IDLE, turn_id=turn_id)
        elif event_type == DeviceEventType.REPEATED_WAKE:
            self._set_state(CloudPipelineState.IDLE, turn_id=turn_id, device_state_hint=DeviceStateHint.LISTENING)
        elif event_type in (DeviceEventType.VOLUME_DOWN, DeviceEventType.NEGATIVE_FEEDBACK):
            self._emit("control_result", turn_id=turn_id, data={"event_type": event_type, "metadata": metadata or {}})
        elif event_type in (DeviceEventType.WS_CONNECTED, DeviceEventType.WS_DISCONNECTED):
            self._emit("control_result", turn_id=turn_id, data={"event_type": event_type})
        else:
            return {"ok": False, "phase": "invalid_request", "message": f"unsupported event_type: {event_type}"}
        self.last_active_at = time.monotonic()
        return {
            "ok": True,
            "device_id": self.device_id,
            "session_id": self.active_session_id or session_id,
            "turn_id": turn_id or self.current_turn_id,
            "state": self.state,
            "cloud_state": self.state,
            "device_state_hint": self.device_state_hint,
            "event_type": event_type,
            "ws_connected": self.event_sink.is_connected(self.device_id),
        }

    def _set_state(
        self,
        state: str,
        *,
        turn_id: str | None = None,
        phase: str | None = None,
        device_state_hint: str | None = None,
    ) -> None:
        self.state = state
        self.status = state
        self.device_state_hint = device_state_hint
        data = {"state": state, "cloud_state": state, "phase": phase or state}
        if device_state_hint:
            data["device_state_hint"] = device_state_hint
        self._emit("session_state", turn_id=turn_id, data=data)

    def _emit(
        self,
        event_type: str,
        *,
        session_id: str | None = None,
        turn_id: str | None = None,
        data: dict[str, Any] | None = None,
    ) -> None:
        event = SessionEvent(
            type=event_type,
            device_id=self.device_id,
            session_id=session_id if session_id is not None else self.active_session_id,
            turn_id=turn_id if turn_id is not None else self.current_turn_id,
            data=data or {},
        )
        self._session_events.append(event.to_dict())
        self.event_sink.send_event(self.device_id, event)

    def _build_and_synthesize_sentence(
        self,
        sentence: str,
        request: Any,
        chunks: list[dict[str, Any]],
        tts_elapsed_ms: float,
        first_url: str,
        audio_format: str,
        t_start: float,
        turn_id: str,
        tts_first_audio_ms: float | None,
    ) -> tuple[float, str, str, float | None]:
        sentence_result = build_reply_text(sentence, phase="ok")
        if sentence_result.reason == "empty_after_clean":
            return tts_elapsed_ms, first_url, audio_format, tts_first_audio_ms
        clean_sentence = sentence_result.reply_text
        seq = len(chunks) + 1
        self._emit("reply_sentence", turn_id=turn_id, data={"text": clean_sentence, "seq": seq})
        self._set_state(CloudPipelineState.SYNTHESIZING, turn_id=turn_id, phase="tts")
        t_tts = time.monotonic()
        pcm_payload = _synthesize_one(self.tts_client, clean_sentence, request, chunks, turn_id)
        tts_elapsed_ms += (time.monotonic() - t_tts) * 1000
        chunk = chunks[-1] if chunks else {}
        if chunk.get("error"):
            self._emit("error", turn_id=turn_id, data={"phase": "tts_error", "seq": seq, "message": chunk.get("error")})
            return tts_elapsed_ms, first_url, audio_format, tts_first_audio_ms
        self._emit("tts_chunk_begin", turn_id=turn_id, data=_tts_chunk_device_payload(chunk, len(chunks)))
        if pcm_payload:
            self.event_sink.send_binary(self.device_id, pcm_payload)
        self._emit("tts_chunk_end", turn_id=turn_id, data={"seq": len(chunks), "bytes": chunk.get("bytes", 0)})
        if not first_url and chunk.get("audio_url"):
            first_url = str(chunk["audio_url"])
            audio_format = str(chunk.get("format") or "")
            tts_first_audio_ms = (time.monotonic() - t_start) * 1000
        return tts_elapsed_ms, first_url, audio_format, tts_first_audio_ms

    # ── text mode ──────────────────────────────────────────────

    def run_text(self, request: SessionTextRequest, session_id: str, trace_id: str) -> dict[str, Any]:
        acquired = self._lock.acquire(timeout=self.lock_timeout_seconds)
        if not acquired:
            return error_envelope("DEVICE_BUSY", f"device is busy: {self.device_id}", trace_id, retryable=True)

        t_start = time.monotonic()
        try:
            self._cancel.clear()
            if self._cancel.is_set():
                return _cancelled_text_envelope(session_id, trace_id)

            self.status = "thinking"
            t0 = time.monotonic()
            result = self.agent_client.run(
                request.task,
                request.workspace,
                mode="session",
                model=request.model,
                timeout_ms=request.timeout_ms,
                device_id=request.device_id,
                session_id=session_id,
                agent_session_key=self._ensure_agent_session_key(session_id),
                metadata=request.metadata,
            )
            agent_ms = (time.monotonic() - t0) * 1000

            if self._cancel.is_set():
                return _cancelled_text_envelope(session_id, trace_id, summary=result.summary,
                    timing_ms=_with_agent_diagnostics(result, {"agent_ms": agent_ms, "total_ms": (time.monotonic() - t_start) * 1000}))

            self.status = "completed"
            data = SessionTextData(
                session_id=session_id,
                status="completed",
                summary=result.summary,
                artifacts=result.artifacts,
                logs_ref=result.logs_ref,
                timing_ms=_with_agent_diagnostics(result, {"agent_ms": agent_ms, "total_ms": (time.monotonic() - t_start) * 1000}),
            )
            return success_envelope(data, trace_id)
        except (TimeoutError, socket.timeout) as exc:
            return error_envelope("AGENT_TIMEOUT", str(exc) or "agent request timed out", trace_id, retryable=True)
        except Exception as exc:
            return error_envelope("AGENT_RUN_FAILED", str(exc) or "agent request failed", trace_id)
        finally:
            self.last_active_at = time.monotonic()
            self._lock.release()

    # ── audio mode ─────────────────────────────────────────────

    def run_audio_streaming(self, request: Any, session_id: str, trace_id: str) -> dict[str, Any]:
        """ASR -> intent precheck -> Agent streaming -> sentence-level TTS."""
        if self.asr_client is None or self.tts_client is None:
            return error_envelope(
                "MISSING_RESOURCE",
                "asr_client and tts_client are required for audio mode",
                trace_id,
            )

        acquired = self._lock.acquire(timeout=self.lock_timeout_seconds)
        if not acquired:
            return error_envelope("DEVICE_BUSY", f"device is busy: {self.device_id}", trace_id, retryable=True)

        turn_id = str(uuid4())
        self.current_turn_id = turn_id
        self._session_events = []
        asr_text = ""
        agent_full_text = ""
        reply_text = ""
        t_start = time.monotonic()
        asr_ms = agent_ms = agent_done_ms = reply_build_ms = tts_ms = 0.0
        agent_first_token_ms: float | None = None
        tts_first_audio_ms: float | None = None
        chunks: list[dict[str, Any]] = []
        first_url = ""
        audio_format = ""
        audio_upload_info: dict[str, Any] = {}

        try:
            self._cancel.clear()
            if self._cancel.is_set():
                return _cancelled_audio_envelope(session_id, trace_id)

            try:
                audio_upload_info = _validate_pcm_upload(request)
            except ValueError as exc:
                self._set_state(CloudPipelineState.ERROR, turn_id=turn_id, phase="audio_invalid_alignment")
                self._emit("error", turn_id=turn_id, data={"phase": "audio_invalid_alignment", "message": str(exc)})
                self._set_state(CloudPipelineState.IDLE, turn_id=turn_id, phase="audio_invalid_alignment")
                return error_envelope("AUDIO_INVALID_ALIGNMENT", str(exc), trace_id)

            self._set_state(CloudPipelineState.TRANSCRIBING, turn_id=turn_id, phase="asr")
            t0 = time.monotonic()
            try:
                asr_result = self.asr_client.transcribe(
                    request.audio_ref,
                    timeout_ms=getattr(request, "timeout_ms", None) or 120000,
                    metadata=getattr(request, "metadata", None),
                )
            except Exception as exc:
                self._set_state(CloudPipelineState.ERROR, turn_id=turn_id, phase="asr_error")
                self._emit("error", turn_id=turn_id, data={"phase": "asr_error", "message": str(exc)})
                return error_envelope("ASR_FAILED", str(exc) or "ASR request failed", trace_id)
            asr_ms = (time.monotonic() - t0) * 1000

            asr_text = asr_result.text or ""
            if not asr_text.strip():
                self._set_state(CloudPipelineState.ERROR, turn_id=turn_id, phase="asr_empty")
                self._emit("error", turn_id=turn_id, data={"phase": "asr_empty"})
                self._set_state(CloudPipelineState.IDLE, turn_id=turn_id, phase="asr_empty")
                return error_envelope("ASR_FAILED", "ASR returned empty transcription", trace_id)
            self._emit("asr_result", turn_id=turn_id, data={
                "text": asr_text,
                "language": asr_result.language,
                "duration_ms": asr_result.duration_ms,
            })

            if self._cancel.is_set():
                return _cancelled_audio_envelope(session_id, trace_id,
                    asr_text=asr_text, asr_language=asr_result.language, asr_duration_ms=asr_result.duration_ms,
                    timing_ms={"asr_ms": asr_ms, "total_ms": (time.monotonic() - t_start) * 1000})

            intent = precheck_intent(asr_text, session_state=self.state)
            self._emit("control_result", turn_id=turn_id, data={"intent_precheck": intent.to_dict()})
            if not intent.should_call_agent:
                next_state = _cloud_state(intent.session_state or CloudPipelineState.IDLE)
                self._set_state(next_state, turn_id=turn_id, phase=intent.intent_type)
                data = SessionAudioData(
                    session_id=session_id,
                    status=self.state,
                    asr_text=asr_text,
                    agent_summary="",
                    reply_text=intent.reply_text,
                    tts_audio_url="",
                    tts_format="",
                    asr_details={"language": asr_result.language, "duration_ms": asr_result.duration_ms},
                    timing_ms={"asr_ms": asr_ms, "total_ms": (time.monotonic() - t_start) * 1000},
                    turn_id=turn_id,
                    state=self.state,
                    cloud_state=self.state,
                    device_state_hint=self.device_state_hint,
                    agent_session_key=self._ensure_agent_session_key(session_id),
                    session_events=list(self._session_events),
                )
                return success_envelope(data, trace_id)

            self._set_state(CloudPipelineState.THINKING, turn_id=turn_id, phase="agent")
            task = getattr(request, "task", None) or asr_text
            stream_method = getattr(self.agent_client, "run_streaming", None)
            request_metadata = getattr(request, "metadata", None)
            if intent.metadata:
                base_metadata = request_metadata if isinstance(request_metadata, dict) else {}
                request_metadata = {**base_metadata, **intent.metadata}

            t_agent_start = time.monotonic()
            tts_elapsed_ms = 0.0
            buffer = ""
            try:
                if stream_method is None:
                    agent_result = self.agent_client.run(
                        task,
                        getattr(request, "workspace", ""),
                        mode="session",
                        model=getattr(request, "model", None),
                        timeout_ms=getattr(request, "timeout_ms", None) or 120000,
                        device_id=getattr(request, "device_id", ""),
                        session_id=session_id,
                        agent_session_key=self._ensure_agent_session_key(session_id),
                        metadata=request_metadata,
                    )
                    agent_full_text = agent_result.summary
                    buffer = agent_full_text
                    agent_done_ms = (time.monotonic() - t_agent_start) * 1000
                else:
                    for event in stream_method(
                        task,
                        getattr(request, "workspace", ""),
                        mode="session",
                        model=getattr(request, "model", None),
                        timeout_ms=getattr(request, "timeout_ms", None) or 120000,
                        device_id=getattr(request, "device_id", ""),
                        session_id=session_id,
                        agent_session_key=self._ensure_agent_session_key(session_id),
                        metadata=request_metadata,
                    ):
                        if self._cancel.is_set():
                            break
                        if event.get("done"):
                            agent_done_ms = event.get("done_ms", 0)
                            agent_first_token_ms = event.get("first_token_ms") or agent_first_token_ms
                            agent_full_text = event.get("full_text", agent_full_text)
                            break
                        delta = event.get("delta", "")
                        if not delta:
                            continue
                        if agent_first_token_ms is None:
                            agent_first_token_ms = event.get("first_token_ms", 0)
                        agent_full_text += delta
                        buffer += delta
                        self._emit("reply_text_delta", turn_id=turn_id, data={"text": delta})
                        sentences, buffer = consume_complete_sentences(buffer)
                        for sentence in sentences:
                            tts_elapsed_ms, first_url, audio_format, tts_first_audio_ms = self._build_and_synthesize_sentence(
                                sentence, request, chunks, tts_elapsed_ms, first_url, audio_format, t_start, turn_id, tts_first_audio_ms,
                            )
            except (TimeoutError, socket.timeout) as exc:
                self._set_state(CloudPipelineState.ERROR, turn_id=turn_id, phase="agent_timeout")
                self._emit("error", turn_id=turn_id, data={"phase": "agent_timeout", "message": str(exc)})
                self._set_state(CloudPipelineState.IDLE, turn_id=turn_id, phase="agent_timeout")
                return error_envelope("AGENT_TIMEOUT", str(exc) or "agent streaming timed out", trace_id, retryable=True)
            except Exception as exc:
                self._set_state(CloudPipelineState.ERROR, turn_id=turn_id, phase="agent_error")
                self._emit("error", turn_id=turn_id, data={"phase": "agent_error", "message": str(exc)})
                self._set_state(CloudPipelineState.IDLE, turn_id=turn_id, phase="agent_error")
                return error_envelope("AGENT_RUN_FAILED", str(exc) or "agent streaming failed", trace_id)

            agent_ms = agent_done_ms or (time.monotonic() - t_agent_start - (tts_elapsed_ms / 1000)) * 1000

            t_reply = time.monotonic()
            reply_result = build_reply_text(agent_full_text, phase="ok")
            reply_build_ms = (time.monotonic() - t_reply) * 1000
            reply_text = reply_result.reply_text

            # synthesize remaining buffer
            tail = buffer.strip()
            if tail and not self._cancel.is_set():
                for sentence in split_sentences(tail):
                    tts_elapsed_ms, first_url, audio_format, tts_first_audio_ms = self._build_and_synthesize_sentence(
                        sentence, request, chunks, tts_elapsed_ms, first_url, audio_format, t_start, turn_id, tts_first_audio_ms,
                    )

            tts_ms = tts_elapsed_ms
            total_ms = (time.monotonic() - t_start) * 1000

            if self._cancel.is_set():
                return _cancelled_audio_envelope(session_id, trace_id,
                    asr_text=asr_text, asr_language=asr_result.language, asr_duration_ms=asr_result.duration_ms,
                    agent_summary=agent_full_text, reply_text=reply_text, tts_chunks=chunks,
                    timing_ms={"asr_ms": asr_ms, "agent_ms": agent_ms, "reply_build_ms": reply_build_ms, "tts_ms": tts_ms,
                               "agent_first_token_ms": agent_first_token_ms, "agent_done_ms": agent_done_ms,
                               "tts_first_audio_ms": tts_first_audio_ms, "tts_chunk_count": len(chunks),
                               "total_ms": total_ms})

            if not first_url:
                self._set_state(CloudPipelineState.ERROR, turn_id=turn_id, phase="tts_error")
                self._emit("error", turn_id=turn_id, data={"phase": "tts_error", "message": "TTS sentence synthesis returned no audio"})
                self._set_state(CloudPipelineState.IDLE, turn_id=turn_id, phase="tts_error")
                return error_envelope("TTS_FAILED", "TTS sentence synthesis returned no audio", trace_id)

            self._set_state(CloudPipelineState.IDLE, turn_id=turn_id, phase="tts_done", device_state_hint=DeviceStateHint.LISTENING)
            self._emit("tts_done", turn_id=turn_id, data={"chunk_count": len(chunks)})
            data = SessionAudioData(
                session_id=session_id,
                status=self.state,
                asr_text=asr_text,
                agent_summary=agent_full_text,
                reply_text=reply_text,
                tts_audio_url=first_url,
                tts_format=audio_format,
                asr_details={
                    "language": asr_result.language,
                    "duration_ms": asr_result.duration_ms,
                    "audio_upload": audio_upload_info,
                },
                timing_ms={
                    "asr_ms": asr_ms,
                    "agent_ms": agent_ms,
                    "agent_first_token_ms": agent_first_token_ms,
                    "agent_done_ms": agent_done_ms,
                    "reply_build_ms": reply_build_ms,
                    "tts_ms": tts_ms,
                    "tts_first_audio_ms": tts_first_audio_ms,
                    "tts_chunk_count": len(chunks),
                    "total_ms": total_ms,
                    "audio_tail_remainder_bytes": audio_upload_info.get("audio_tail_remainder_bytes"),
                },
                tts_chunks=chunks if chunks else None,
                reply_transform=asdict(reply_result),
                turn_id=turn_id,
                state=self.state,
                cloud_state=self.state,
                device_state_hint=self.device_state_hint,
                agent_session_key=self._ensure_agent_session_key(session_id),
                session_events=list(self._session_events),
            )
            return success_envelope(data, trace_id)
        finally:
            self.last_active_at = time.monotonic()
            self._lock.release()

    def run_audio(self, request: Any, session_id: str, trace_id: str) -> dict[str, Any]:
        if self.asr_client is None or self.tts_client is None:
            return error_envelope(
                "MISSING_RESOURCE",
                "asr_client and tts_client are required for audio mode",
                trace_id,
            )

        acquired = self._lock.acquire(timeout=self.lock_timeout_seconds)
        if not acquired:
            return error_envelope("DEVICE_BUSY", f"device is busy: {self.device_id}", trace_id, retryable=True)

        asr_text = ""
        agent_summary = ""
        reply_text = ""
        t_start = time.monotonic()
        asr_ms = agent_ms = reply_build_ms = tts_ms = 0.0

        try:
            self._cancel.clear()
            if self._cancel.is_set():
                return _cancelled_audio_envelope(session_id, trace_id)

            # Step 1: ASR
            self.status = "transcribing"
            t0 = time.monotonic()
            try:
                asr_result = self.asr_client.transcribe(
                    request.audio_ref,
                    timeout_ms=request.timeout_ms,
                    metadata=request.metadata,
                )
            except Exception as exc:
                return error_envelope("ASR_FAILED", str(exc) or "ASR request failed", trace_id)
            asr_ms = (time.monotonic() - t0) * 1000

            asr_text = asr_result.text or ""
            if not asr_text.strip():
                return error_envelope("ASR_FAILED", "ASR returned empty transcription", trace_id)

            if self._cancel.is_set():
                return _cancelled_audio_envelope(session_id, trace_id,
                    asr_text=asr_text, asr_language=asr_result.language, asr_duration_ms=asr_result.duration_ms,
                    timing_ms={"asr_ms": asr_ms, "total_ms": (time.monotonic() - t_start) * 1000})

            # Step 2: Agent
            self.status = "thinking"
            task = getattr(request, "task", None) or asr_text
            text_request = SessionTextRequest(
                task=task,
                workspace=request.workspace,
                user_id=request.user_id,
                device_id=request.device_id,
                session_id=session_id,
                model=request.model,
                metadata=request.metadata,
                timeout_ms=request.timeout_ms,
            )
            t0 = time.monotonic()
            try:
                agent_result = self.agent_client.run(
                    text_request.task,
                    text_request.workspace,
                    mode="session",
                    model=text_request.model,
                    timeout_ms=text_request.timeout_ms,
                    device_id=text_request.device_id,
                    session_id=session_id,
                    agent_session_key=self._ensure_agent_session_key(session_id),
                    metadata=text_request.metadata,
                )
            except Exception as exc:
                return error_envelope("AGENT_RUN_FAILED", str(exc) or "agent request failed", trace_id)
            agent_ms = (time.monotonic() - t0) * 1000

            agent_summary = agent_result.summary
            t_reply = time.monotonic()
            reply_result = build_reply_text(agent_summary, phase="ok")
            reply_build_ms = (time.monotonic() - t_reply) * 1000
            reply_text = reply_result.reply_text

            if self._cancel.is_set():
                return _cancelled_audio_envelope(session_id, trace_id,
                    asr_text=asr_text, asr_language=asr_result.language, asr_duration_ms=asr_result.duration_ms,
                    agent_summary=agent_summary, reply_text=reply_text,
                    timing_ms=_with_agent_diagnostics(agent_result, {"asr_ms": asr_ms, "agent_ms": agent_ms, "reply_build_ms": reply_build_ms, "total_ms": (time.monotonic() - t_start) * 1000}))

            # Step 3: TTS (sentence-level)
            self.status = CloudPipelineState.SYNTHESIZING
            t0 = time.monotonic()
            chunks, first_url, audio_format = _synthesize_sentences(
                self.tts_client, reply_text, request, self._cancel,
            )
            tts_ms = (time.monotonic() - t0) * 1000

            if not first_url:
                return error_envelope("TTS_FAILED", "TTS sentence synthesis returned no audio", trace_id)

            if self._cancel.is_set():
                return _cancelled_audio_envelope(session_id, trace_id,
                    asr_text=asr_text, asr_language=asr_result.language, asr_duration_ms=asr_result.duration_ms,
                    agent_summary=agent_summary, reply_text=reply_text, tts_chunks=chunks,
                    timing_ms=_with_agent_diagnostics(agent_result, {
                        "asr_ms": asr_ms, "agent_ms": agent_ms, "reply_build_ms": reply_build_ms, "tts_ms": tts_ms,
                        "total_ms": (time.monotonic() - t_start) * 1000,
                    }))

            self.status = "completed"
            data = SessionAudioData(
                session_id=session_id,
                status="completed",
                asr_text=asr_text,
                agent_summary=agent_summary,
                reply_text=reply_text,
                tts_audio_url=first_url,
                tts_format=audio_format,
                asr_details={
                    "language": asr_result.language,
                    "duration_ms": asr_result.duration_ms,
                },
                timing_ms=_with_agent_diagnostics(agent_result, {
                    "asr_ms": asr_ms,
                    "agent_ms": agent_ms,
                    "reply_build_ms": reply_build_ms,
                    "tts_ms": tts_ms,
                    "tts_chunk_count": len(chunks),
                    "total_ms": (time.monotonic() - t_start) * 1000,
                }),
                tts_chunks=chunks if chunks else None,
                reply_transform=asdict(reply_result),
                state=CloudPipelineState.IDLE,
                cloud_state=CloudPipelineState.IDLE,
                agent_session_key=self._ensure_agent_session_key(session_id),
            )
            return success_envelope(data, trace_id)
        finally:
            self.last_active_at = time.monotonic()
            self._lock.release()


    def _ensure_agent_session_key(self, session_id: str) -> str:
        if not self.agent_session_key or self.active_session_id != session_id:
            self.active_session_id = session_id
            self.agent_session_key = _agent_session_key(self.device_id, session_id)
        return self.agent_session_key



def _split_sentences(text: str) -> list[str]:
    return split_sentences(text)


def _agent_session_key(device_id: str, session_id: str) -> str:
    return hashlib.sha256(f"{device_id}:{session_id}".encode("utf-8")).hexdigest()


def _cloud_state(state: str | None) -> str:
    if state == SessionState.LISTENING:
        return CloudPipelineState.IDLE
    allowed = {
        CloudPipelineState.IDLE,
        CloudPipelineState.TRANSCRIBING,
        CloudPipelineState.THINKING,
        CloudPipelineState.SYNTHESIZING,
        CloudPipelineState.CANCELLING,
        CloudPipelineState.ERROR,
    }
    return state if state in allowed else CloudPipelineState.IDLE


def _synthesize_one(
    tts_client: Any, sentence: str, request: Any, chunks: list[dict[str, Any]], turn_id: str | None = None,
) -> bytes:
    try:
        tts_result = tts_client.synthesize(
            sentence,
            timeout_ms=getattr(request, "timeout_ms", None) or 120000,
            metadata=getattr(request, "metadata", None),
        )
        normalized = _normalize_tts_result(tts_result.audio_url, turn_id=turn_id, seq=len(chunks) + 1)
        metadata = normalized.metadata()
        chunks.append({
            "text": sentence,
            "audio_url": tts_result.audio_url,
            "format": tts_result.format,
            "tts_original_path": str(normalized.original_path),
            "pcm_path": str(normalized.pcm_path),
            **metadata,
        })
        return normalized.pcm_bytes
    except Exception as exc:
        chunks.append({
            "text": sentence,
            "audio_url": "",
            "format": "",
            "error": str(exc) or "TTS request failed",
        })
        return b""


def _synthesize_sentences(
    tts_client: Any, text: str, request: Any, cancel: threading.Event,
) -> tuple[list[dict[str, Any]], str, str]:
    sentences = _split_sentences(text)
    if not sentences:
        sentences = [text]
    chunks: list[dict[str, Any]] = []
    first_url = ""
    audio_format = ""
    for sentence in sentences:
        if cancel.is_set():
            break
        try:
            tts_result = tts_client.synthesize(
                sentence,
                timeout_ms=getattr(request, "timeout_ms", None) or 120000,
                metadata=getattr(request, "metadata", None),
            )
            normalized = _normalize_tts_result(tts_result.audio_url, turn_id=None, seq=len(chunks) + 1)
        except Exception:
            continue
        chunks.append({
            "text": sentence,
            "audio_url": tts_result.audio_url,
            "format": tts_result.format,
            "tts_original_path": str(normalized.original_path),
            "pcm_path": str(normalized.pcm_path),
            **normalized.metadata(),
        })
        if not first_url:
            first_url = tts_result.audio_url
            audio_format = tts_result.format
    return chunks, first_url or "", audio_format or ""


def _normalize_tts_result(audio_ref: str, *, turn_id: str | None, seq: int) -> Any:
    base = Path(tempfile.gettempdir()) / "pixel-soul-cloud" / "tts"
    base.mkdir(parents=True, exist_ok=True)
    safe_turn = turn_id or uuid4().hex
    original_path = base / f"tts_original_{safe_turn}_seq{seq}.wav"
    pcm_path = base / f"tts_pcm_{safe_turn}_seq{seq}.pcm"
    return normalize_to_pcm_s16le(audio_ref, pcm_path, original_output_path=original_path)


def _tts_chunk_device_payload(chunk: dict[str, Any], seq: int) -> dict[str, Any]:
    return {
        "seq": seq,
        "text": chunk.get("text") or "",
        "audio_format": chunk.get("audio_format") or "pcm_s16le",
        "sample_rate": chunk.get("sample_rate") or 16000,
        "channels": chunk.get("channels") or 1,
        "bits_per_sample": chunk.get("bits_per_sample") or 16,
        "endian": chunk.get("endian") or "little",
        "bytes": chunk.get("bytes") or 0,
        "duration_ms": chunk.get("duration_ms"),
    }


def _validate_pcm_upload(request: Any) -> dict[str, Any]:
    metadata = getattr(request, "metadata", None)
    metadata = metadata if isinstance(metadata, dict) else {}
    audio_format = metadata.get("audio_format") if isinstance(metadata.get("audio_format"), dict) else {}
    codec = str(audio_format.get("codec") or audio_format.get("format") or "").lower()
    if codec and codec != "pcm_s16le":
        return {}
    audio_ref = str(getattr(request, "audio_ref", "") or "")
    path_value = audio_ref[7:] if audio_ref.startswith("file://") else audio_ref
    path = Path(path_value)
    if not path.is_file() or path.suffix.lower() != ".pcm":
        return {}
    channels = int(audio_format.get("channels") or 1)
    sample_rate = int(audio_format.get("sample_rate") or 16000)
    bits_per_sample = int(audio_format.get("bits_per_sample") or 16)
    frame_align = max(1, (bits_per_sample // 8) * channels)
    byte_count = path.stat().st_size
    if byte_count % frame_align != 0:
        raise ValueError("PCM byte count is not sample aligned")
    frame_bytes = int(sample_rate * 0.02) * frame_align
    return {
        "format": "pcm_s16le",
        "sample_rate": sample_rate,
        "channels": channels,
        "bits_per_sample": bits_per_sample,
        "bytes": byte_count,
        "requires_frame_alignment": False,
        "requires_sample_alignment": True,
        "audio_tail_remainder_bytes": byte_count % frame_bytes if frame_bytes > 0 else 0,
    }


def _with_agent_diagnostics(agent_result: Any, timing_ms: dict[str, Any]) -> dict[str, Any]:
    diagnostics = getattr(agent_result, "diagnostics", None)
    if isinstance(diagnostics, dict):
        timing_ms.update(diagnostics)
    logs_ref = getattr(agent_result, "logs_ref", None)
    if isinstance(logs_ref, str) and logs_ref:
        timing_ms["agent_logs_ref"] = logs_ref
    return timing_ms


# ── cancelled envelope helpers ─────────────────────────────────

def _cancelled_text_envelope(
    session_id: str, trace_id: str, *, summary: str = "",
    timing_ms: dict[str, Any] | None = None,
) -> dict[str, Any]:
    data = SessionTextData(
        session_id=session_id,
        status="cancelled",
        summary=summary,
        artifacts=[],
        logs_ref=None,
        timing_ms=timing_ms,
    )
    return success_envelope(data, trace_id)


def _cancelled_audio_envelope(
    session_id: str,
    trace_id: str,
    *,
    asr_text: str = "",
    agent_summary: str = "",
    reply_text: str = "",
    asr_language: str | None = None,
    asr_duration_ms: int | None = None,
    timing_ms: dict[str, Any] | None = None,
    tts_chunks: list[dict[str, Any]] | None = None,
) -> dict[str, Any]:
    data = SessionAudioData(
        session_id=session_id,
        status="cancelled",
        asr_text=asr_text,
        agent_summary=agent_summary,
        reply_text=reply_text or agent_summary,
        tts_audio_url="",
        tts_format="",
        asr_details={"language": asr_language, "duration_ms": asr_duration_ms},
        timing_ms=timing_ms,
        tts_chunks=tts_chunks,
    )
    return success_envelope(data, trace_id)
