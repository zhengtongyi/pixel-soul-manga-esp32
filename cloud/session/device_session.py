from __future__ import annotations

import re
import socket
import threading
import time
from typing import Any

from .types import SessionAudioData, SessionTextData, SessionTextRequest, error_envelope, success_envelope

_SENTENCE_RE = re.compile(r"(.+?[。！？!?；;～])", re.S)


class DeviceSession:
    def __init__(
        self,
        device_id: str,
        agent_client: Any,
        *,
        asr_client: Any = None,
        tts_client: Any = None,
        lock_timeout_seconds: float = 0.0,
    ):
        self.device_id = device_id
        self.agent_client = agent_client
        self.asr_client = asr_client
        self.tts_client = tts_client
        self.lock_timeout_seconds = lock_timeout_seconds
        self.created_at = time.monotonic()
        self.last_active_at = self.created_at
        self.status = "idle"
        self._lock = threading.Lock()
        self._cancel = threading.Event()

    # ── external control ───────────────────────────────────────

    def cancel(self):
        self._cancel.set()
        self.status = "cancelling"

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
                user_id=request.user_id,
                device_id=request.device_id,
                session_id=session_id,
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
        """ASR → Agent SSE streaming → sentence-level TTS.

        TTS is triggered as soon as a sentence boundary is detected in the
        streaming Agent output, rather than waiting for the full response.
        """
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
        agent_full_text = ""
        t_start = time.monotonic()
        asr_ms = agent_first_token_ms = agent_done_ms = tts_ms = 0.0
        chunks: list[dict[str, Any]] = []
        first_url = ""
        audio_format = ""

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
                    timeout_ms=getattr(request, "timeout_ms", None) or 120000,
                    metadata=getattr(request, "metadata", None),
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

            # Step 2: Agent SSE streaming + sentence-level TTS
            self.status = "thinking"
            task = getattr(request, "task", None) or asr_text
            stream_method = getattr(self.agent_client, "run_streaming", None)
            if stream_method is None:
                return error_envelope("AGENT_RUN_FAILED", "agent client does not support streaming", trace_id)

            t_agent_start = time.monotonic()
            buffer = ""
            try:
                for event in stream_method(
                    task,
                    getattr(request, "workspace", ""),
                    mode="session",
                    model=getattr(request, "model", None),
                    timeout_ms=getattr(request, "timeout_ms", None) or 120000,
                    user_id=getattr(request, "user_id", ""),
                    device_id=getattr(request, "device_id", ""),
                    session_id=session_id,
                    metadata=getattr(request, "metadata", None),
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

                    # synthesize complete sentences immediately
                    while True:
                        m = _SENTENCE_RE.match(buffer)
                        if m is None:
                            break
                        sentence = m.group(1).strip()
                        buffer = buffer[m.end():]
                        if not sentence:
                            continue
                        if self._cancel.is_set():
                            break
                        self.status = "synthesizing"
                        _synthesize_one(self.tts_client, sentence, request, chunks)
                        if not first_url and chunks:
                            first_url = chunks[0]["audio_url"]
                            audio_format = chunks[0]["format"]
                        self.status = "thinking"
            except Exception as exc:
                return error_envelope("AGENT_RUN_FAILED", str(exc) or "agent streaming failed", trace_id)

            agent_ms = (time.monotonic() - t_agent_start) * 1000

            # synthesize remaining buffer
            tail = buffer.strip()
            if tail and not self._cancel.is_set():
                self.status = "synthesizing"
                _synthesize_one(self.tts_client, tail, request, chunks)
                if not first_url and chunks:
                    first_url = chunks[0]["audio_url"]
                    audio_format = chunks[0]["format"]

            tts_ms = (time.monotonic() - t_agent_start - (agent_done_ms or 0)) if agent_done_ms else 0
            total_ms = (time.monotonic() - t_start) * 1000

            if self._cancel.is_set():
                return _cancelled_audio_envelope(session_id, trace_id,
                    asr_text=asr_text, asr_language=asr_result.language, asr_duration_ms=asr_result.duration_ms,
                    agent_summary=agent_full_text, tts_chunks=chunks,
                    timing_ms={"asr_ms": asr_ms, "agent_ms": agent_ms, "tts_ms": tts_ms,
                               "agent_first_token_ms": agent_first_token_ms, "agent_done_ms": agent_done_ms,
                               "total_ms": total_ms})

            if not first_url:
                return error_envelope("TTS_FAILED", "TTS sentence synthesis returned no audio", trace_id)

            self.status = "completed"
            data = SessionAudioData(
                session_id=session_id,
                status="completed",
                asr_text=asr_text,
                agent_summary=agent_full_text,
                tts_audio_url=first_url,
                tts_format=audio_format,
                asr_details={
                    "language": asr_result.language,
                    "duration_ms": asr_result.duration_ms,
                },
                timing_ms={
                    "asr_ms": asr_ms,
                    "agent_ms": agent_ms,
                    "agent_first_token_ms": agent_first_token_ms,
                    "agent_done_ms": agent_done_ms,
                    "tts_ms": tts_ms,
                    "tts_chunk_count": len(chunks),
                    "total_ms": total_ms,
                },
                tts_chunks=chunks if chunks else None,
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
        t_start = time.monotonic()
        asr_ms = agent_ms = tts_ms = 0.0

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
                    user_id=text_request.user_id,
                    device_id=text_request.device_id,
                    session_id=session_id,
                    metadata=text_request.metadata,
                )
            except Exception as exc:
                return error_envelope("AGENT_RUN_FAILED", str(exc) or "agent request failed", trace_id)
            agent_ms = (time.monotonic() - t0) * 1000

            agent_summary = agent_result.summary

            if self._cancel.is_set():
                return _cancelled_audio_envelope(session_id, trace_id,
                    asr_text=asr_text, asr_language=asr_result.language, asr_duration_ms=asr_result.duration_ms,
                    agent_summary=agent_summary,
                    timing_ms=_with_agent_diagnostics(agent_result, {"asr_ms": asr_ms, "agent_ms": agent_ms, "total_ms": (time.monotonic() - t_start) * 1000}))

            # Step 3: TTS (sentence-level)
            self.status = "synthesizing"
            t0 = time.monotonic()
            chunks, first_url, audio_format = _synthesize_sentences(
                self.tts_client, agent_summary, request, self._cancel,
            )
            tts_ms = (time.monotonic() - t0) * 1000

            if not first_url:
                return error_envelope("TTS_FAILED", "TTS sentence synthesis returned no audio", trace_id)

            if self._cancel.is_set():
                return _cancelled_audio_envelope(session_id, trace_id,
                    asr_text=asr_text, asr_language=asr_result.language, asr_duration_ms=asr_result.duration_ms,
                    agent_summary=agent_summary, tts_chunks=chunks,
                    timing_ms=_with_agent_diagnostics(agent_result, {
                        "asr_ms": asr_ms, "agent_ms": agent_ms, "tts_ms": tts_ms,
                        "total_ms": (time.monotonic() - t_start) * 1000,
                    }))

            self.status = "completed"
            data = SessionAudioData(
                session_id=session_id,
                status="completed",
                asr_text=asr_text,
                agent_summary=agent_summary,
                tts_audio_url=first_url,
                tts_format=audio_format,
                asr_details={
                    "language": asr_result.language,
                    "duration_ms": asr_result.duration_ms,
                },
                timing_ms=_with_agent_diagnostics(agent_result, {
                    "asr_ms": asr_ms,
                    "agent_ms": agent_ms,
                    "tts_ms": tts_ms,
                    "tts_chunk_count": len(chunks),
                    "total_ms": (time.monotonic() - t_start) * 1000,
                }),
                tts_chunks=chunks if chunks else None,
            )
            return success_envelope(data, trace_id)
        finally:
            self.last_active_at = time.monotonic()
            self._lock.release()



def _split_sentences(text: str) -> list[str]:
    parts = _SENTENCE_RE.findall(text)
    if not parts:
        return [text] if text.strip() else []
    result = [s.strip() for s in parts if s.strip()]
    # capture trailing text after the last delimiter
    end = 0
    for m in _SENTENCE_RE.finditer(text):
        end = m.end()
    tail = text[end:].strip()
    if tail:
        result.append(tail)
    return result


def _synthesize_one(
    tts_client: Any, sentence: str, request: Any, chunks: list[dict[str, Any]],
) -> None:
    try:
        tts_result = tts_client.synthesize(
            sentence,
            timeout_ms=getattr(request, "timeout_ms", None) or 120000,
            metadata=getattr(request, "metadata", None),
        )
        chunks.append({
            "text": sentence,
            "audio_url": tts_result.audio_url,
            "format": tts_result.format,
        })
    except Exception:
        pass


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
        except Exception:
            continue
        chunks.append({
            "text": sentence,
            "audio_url": tts_result.audio_url,
            "format": tts_result.format,
        })
        if not first_url:
            first_url = tts_result.audio_url
            audio_format = tts_result.format
    return chunks, first_url or "", audio_format or ""


def _with_agent_diagnostics(agent_result: Any, timing_ms: dict[str, Any]) -> dict[str, Any]:
    diagnostics = getattr(agent_result, "diagnostics", None)
    if isinstance(diagnostics, dict):
        timing_ms.update(diagnostics)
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
        tts_audio_url="",
        tts_format="",
        asr_details={"language": asr_language, "duration_ms": asr_duration_ms},
        timing_ms=timing_ms,
        tts_chunks=tts_chunks,
    )
    return success_envelope(data, trace_id)
