from __future__ import annotations

import asyncio
import logging
import time
from collections.abc import Awaitable
from contextlib import suppress
from dataclasses import dataclass, field
from typing import Protocol

from cloud_new.pipeline.pre_agent_router import route_pre_agent_text
from cloud_new.pipeline.types import (
    AudioTurnInput,
    AudioUploadInfo,
    DeviceSessionInfo,
    derive_agent_session_key,
)
from cloud_new.pipeline.voice_pipeline import PipelineAudioChunk, PipelineError, VoicePipeline


_LOG = logging.getLogger(__name__)
_REJECTED_AUDIO_DRAIN_TIMEOUT_S = 0.05
_BUSY_RECV_POLL_TIMEOUT_S = 0.5
_PUBLIC_ERROR_MESSAGES = {
    "internal_error": "internal error",
    "asr_failed": "ASR failed",
    "asr_provider_busy": "ASR provider busy",
    "agent_failed": "Agent failed",
    "tts_failed": "TTS failed",
    "tts_provider_busy": "TTS provider busy",
    "audio_normalize_failed": "audio normalize failed",
}


def _elapsed_ms(started: float) -> int:
    return int((time.monotonic() - started) * 1000)


@dataclass(frozen=True)
class DeviceAudioStreamConfig:
    """单向音频能力；connect 会分别上报 input/output。"""

    format: str = "pcm_s16le"
    sample_rate: int = 16000
    channels: int = 1
    bits_per_sample: int = 16
    gain_db: int = 0


@dataclass(frozen=True)
class DeviceAudioConfig:
    """设备本次连接上报的音频能力；Cloud MVP 不持久记录。"""

    input: DeviceAudioStreamConfig = field(default_factory=DeviceAudioStreamConfig)
    output: DeviceAudioStreamConfig = field(default_factory=DeviceAudioStreamConfig)


class DeviceWebSocketTransport(Protocol):
    """DeviceSession 拥有的最小 WebSocket I/O 接口。"""

    async def recv_json(self, timeout_s: float | None = None) -> dict[str, object]: ...

    async def recv_binary(self) -> bytes: ...

    async def send_json(self, payload: dict[str, object]) -> None: ...

    async def send_binary(self, payload: bytes) -> None: ...

    async def close(self) -> None: ...


@dataclass(frozen=True)
class _VoiceJob:
    kind: str
    trace_id: str | None = None
    turn_id: str | None = None
    audio: AudioTurnInput | None = None


class DeviceSession:
    """单设备连接 owner：接收设备消息，串行调用 VoicePipeline，并直接下发结果。"""

    def __init__(
        self,
        *,
        device_id: str,
        pipeline: VoicePipeline,
        transport: DeviceWebSocketTransport,
        audio_config: DeviceAudioConfig | None = None,
        idle_timeout_s: float | None = None,
    ) -> None:
        self.device_id = device_id
        self.audio_config = audio_config or DeviceAudioConfig()
        self._pipeline = pipeline
        self._transport = transport
        self._idle_timeout_s = idle_timeout_s
        self._active_session_id: str | None = None
        self._agent_session_key: str | None = None
        self._current_turn_id: str | None = None
        self._voice_jobs: asyncio.Queue[_VoiceJob] = asyncio.Queue(maxsize=1)
        self._voice_worker_task: asyncio.Task[None] | None = None
        self._voice_busy = False
        self._closed = False

    @property
    def is_active(self) -> bool:
        return self._active_session_id is not None and self._agent_session_key is not None

    async def run(self, connect_payload: dict[str, object]) -> None:
        """接管设备连接；Gateway 调用后不再处理该连接上的普通业务消息。"""
        try:
            connect_error = self._connect_error(connect_payload)
            if connect_error is not None:
                await self._send_error(connect_error[0], connect_error[1], trace_id=_trace_id(connect_payload))
                return
            await self._send_json(self._connect_ack_payload(connect_payload))
            self._start_voice_worker()

            # 阶段 1：持续读取同一设备消息；语音耗时任务交给常驻 voice_worker。
            while not self._closed:
                idle_timeout_paused = self._is_voice_busy()
                try:
                    payload = await self._transport.recv_json(timeout_s=self._recv_timeout_s(idle_timeout_paused))
                except asyncio.TimeoutError:
                    if idle_timeout_paused:
                        continue
                    await self.close(reason="idle_timeout")
                    return
                except (EOFError, ConnectionError):
                    break

                try:
                    keep_running = await self._handle_json(payload)
                except (EOFError, ConnectionError):
                    break
                if not keep_running:
                    break
        finally:
            await self.close()

    async def close(self, *, reason: str | None = None) -> None:
        """关闭连接；断连或 Gateway 替换同 device_id session 时调用。"""
        if self._closed:
            return
        self._closed = True
        ended_session_id = self._active_session_id
        if self.is_active or self._current_turn_id is not None:
            await self._end_active_session(trace_id=None, best_effort=True)
        await self._stop_voice_worker()
        if reason is not None:
            await self._best_effort(self._send_disconnect(reason, session_id=ended_session_id))
        await self._best_effort(self._transport.close())

    def snapshot(self) -> DeviceSessionInfo:
        return DeviceSessionInfo(
            device_id=self.device_id,
            active_session_id=self._active_session_id,
            current_turn_id=self._current_turn_id,
        )

    async def _handle_json(self, payload: dict[str, object]) -> bool:
        message_type = payload.get("type")
        if message_type == "hello":
            await self._handle_hello(payload)
            return True
        if message_type == "audio":
            await self._handle_audio_message(payload)
            return True
        if message_type == "cancel":
            await self._handle_cancel(payload)
            return True
        if message_type == "end":
            return await self._handle_end(payload)
        await self._send_error("unsupported_message_type", f"unsupported message type: {message_type}", trace_id=_trace_id(payload))
        return True

    def _connect_error(self, payload: dict[str, object]) -> tuple[str, str] | None:
        if payload.get("type") != "connect":
            return ("expected_connect", "first message must be connect")
        if payload.get("device_id") != self.device_id:
            return ("device_id_mismatch", "connect device_id does not match current session")
        return None

    def _connect_ack_payload(self, payload: dict[str, object]) -> dict[str, object]:
        """connect 只确认本次连接身份；音频能力已由 Gateway 校验并绑定。"""
        return {
            "type": "connect_ack",
            "device_id": self.device_id,
            "accepted": True,
            "trace_id": _trace_id(payload),
            "input_audio_config": self._stream_config_json(self.audio_config.input),
            "output_audio_config": self._stream_config_json(self.audio_config.output),
        }

    async def _handle_hello(self, payload: dict[str, object]) -> None:
        """hello 是幂等唤醒；已有 active session 时只确认，不重复触发问候。"""
        trace_id = _trace_id(payload)
        try:
            session_id = _required_str(payload, "session_id")
        except ValueError as exc:
            await self._send_error("invalid_hello", str(exc), trace_id=trace_id)
            return

        if self.is_active:
            if session_id != self._active_session_id:
                await self._send_error("session_id_mismatch", "hello session_id does not match active session", session_id=session_id, trace_id=trace_id)
                return
            await self._send_json({"type": "hello_ack", "device_id": self.device_id, "started": False, "session_id": session_id, "trace_id": trace_id})
            return
        await self._start_active_session(session_id=session_id, cold_start_warmup=bool(payload.get("cold_start_warmup", True)), trace_id=trace_id)

    async def _handle_audio_message(self, metadata: dict[str, object]) -> None:
        if not self.is_active or not self._active_session_id or not self._agent_session_key:
            await self._send_error("session_not_started", "session is not started", session_id=_optional_valid_str(metadata, "session_id"), turn_id=_optional_valid_str(metadata, "turn_id"), trace_id=_trace_id(metadata))
            await self._drain_rejected_audio_binary()
            return
        try:
            turn_id = _required_str(metadata, "turn_id")
        except ValueError as exc:
            await self._send_error("invalid_audio_metadata", str(exc), session_id=_optional_valid_str(metadata, "session_id"), trace_id=_trace_id(metadata))
            await self._drain_rejected_audio_binary()
            return

        try:
            session_id = _optional_str(metadata, "session_id")
        except ValueError as exc:
            await self._send_error("invalid_audio_metadata", str(exc), turn_id=turn_id, trace_id=_trace_id(metadata))
            await self._drain_rejected_audio_binary()
            return
        if session_id is not None and session_id != self._active_session_id:
            await self._send_error("session_id_mismatch", "audio session_id does not match active session", session_id=session_id, turn_id=turn_id, trace_id=_trace_id(metadata))
            await self._drain_rejected_audio_binary()
            return

        audio_bytes = await self._recv_audio_binary(metadata)
        if audio_bytes is None:
            return
        await self._handle_audio(metadata, audio_bytes, turn_id)

    async def _recv_audio_binary(self, metadata: dict[str, object]) -> bytes | None:
        """audio JSON 后必须紧跟 binary；等待超时按协议缺帧处理。"""
        try:
            if self._idle_timeout_s is None:
                return await self._transport.recv_binary()
            return await asyncio.wait_for(self._transport.recv_binary(), timeout=self._idle_timeout_s)
        except asyncio.TimeoutError:
            await self._send_error("audio_binary_missing", "audio binary frame timed out", session_id=_optional_valid_str(metadata, "session_id"), turn_id=_optional_valid_str(metadata, "turn_id"), trace_id=_trace_id(metadata))
            return None
        except (EOFError, ConnectionError):
            await self._send_error("audio_binary_missing", "audio binary frame is required", session_id=_optional_valid_str(metadata, "session_id"), turn_id=_optional_valid_str(metadata, "turn_id"), trace_id=_trace_id(metadata))
            return None

    async def _handle_audio(self, metadata: dict[str, object], audio_bytes: bytes, turn_id: str) -> None:
        """处理一轮用户录音；ASR/Agent/TTS 失败只结束本 turn，不结束连接。"""
        if self._is_voice_busy():
            await self._send_error("voice_pipeline_busy", "voice pipeline is busy", turn_id=self._current_turn_id, trace_id=_trace_id(metadata))
            return

        try:
            upload = self._audio_upload_info(metadata, audio_bytes)
        except ValueError as exc:
            await self._send_error("invalid_audio_metadata", str(exc), turn_id=turn_id, trace_id=_trace_id(metadata))
            return

        _LOG.info(
            "audio received session=%s turn_id=%s bytes_len=%s duration_ms=%s trace_id=%s",
            self._active_session_id,
            turn_id,
            len(audio_bytes),
            upload.duration_ms,
            _trace_id(metadata),
        )
        self._current_turn_id = turn_id
        audio = AudioTurnInput(audio=audio_bytes, upload=upload, trace_id=_trace_id(metadata))
        self._voice_jobs.put_nowait(_VoiceJob(kind="audio", turn_id=turn_id, trace_id=audio.trace_id, audio=audio))

    async def _start_active_session(self, *, session_id: str, cold_start_warmup: bool = True, trace_id: str | None = None) -> None:
        self._active_session_id = session_id
        self._agent_session_key = derive_agent_session_key(self.device_id, self._active_session_id)
        self._current_turn_id = None

        await self._send_event("session_started", trace_id=trace_id)
        await self._send_json({"type": "hello_ack", "device_id": self.device_id, "started": True, "session_id": self._active_session_id, "trace_id": trace_id})

        if cold_start_warmup:
            await self._submit_wake_turn(trace_id=trace_id)

    async def _handle_end(self, payload: dict[str, object]) -> bool:
        """设备主动结束 session；必须带 session_id，防止旧消息误关新 session。"""
        trace_id = _trace_id(payload)
        try:
            session_id = _required_str(payload, "session_id")
        except ValueError as exc:
            await self._send_error("invalid_end", str(exc), trace_id=trace_id)
            return True

        if not self.is_active or not self._active_session_id:
            await self._send_error("session_not_started", "session is not started", session_id=session_id, trace_id=trace_id)
            return True
        if session_id != self._active_session_id:
            await self._send_error("session_id_mismatch", "end session_id does not match active session", session_id=session_id, trace_id=trace_id)
            return True

        _LOG.info(
            "device requested session end session=%s reason=%s trace_id=%s",
            session_id,
            _optional_valid_str(payload, "reason") or "",
            trace_id,
        )
        # 设备 watchdog 发送 end 后会立即收口连接，session_ended 只能尽力回写。
        await self._end_active_session(trace_id=trace_id, best_effort=True)
        return False

    async def _end_active_session(self, *, trace_id: str | None = None, best_effort: bool, cancel_worker: bool = True) -> None:
        ended_session_id = self._active_session_id
        if cancel_worker:
            self._cancel_voice_worker()

        self._active_session_id = None
        self._agent_session_key = None
        self._current_turn_id = None
        if best_effort:
            await self._best_effort(self._send_event("session_ended", session_id=ended_session_id, trace_id=trace_id))
            return
        await self._send_event("session_ended", session_id=ended_session_id, trace_id=trace_id)

    async def _handle_cancel(self, payload: dict[str, object]) -> None:
        """取消当前 voice job/播放等待，但保留 active session 给下一轮继续使用。"""
        trace_id = _trace_id(payload)
        if not self.is_active or not self._active_session_id:
            await self._send_error("session_not_started", "session is not started", trace_id=trace_id)
            return

        try:
            session_id = _required_str(payload, "session_id")
        except ValueError as exc:
            await self._send_error("invalid_cancel", str(exc), trace_id=trace_id)
            return
        if session_id != self._active_session_id:
            await self._send_error("session_id_mismatch", "cancel session_id does not match active session", trace_id=trace_id)
            return

        try:
            requested_turn_id = _optional_str(payload, "turn_id")
        except ValueError as exc:
            await self._send_error("invalid_cancel", str(exc), session_id=session_id, trace_id=trace_id)
            return
        if self._current_turn_id is not None and requested_turn_id is not None and requested_turn_id != self._current_turn_id:
            await self._send_error("turn_id_mismatch", "cancel turn_id does not match current turn", turn_id=requested_turn_id, trace_id=trace_id)
            return

        event_turn_id = self._current_turn_id or requested_turn_id
        if self._is_voice_busy():
            await self._cancel_voice_job()
        await self._send_turn_cancelled(session_id=session_id, turn_id=event_turn_id, reason=_cancel_reason(payload), trace_id=trace_id)

    def _start_voice_worker(self) -> None:
        if self._voice_worker_task is None or self._voice_worker_task.done():
            self._voice_worker_task = asyncio.create_task(self._voice_worker())

    async def _stop_voice_worker(self) -> None:
        self._cancel_voice_worker()
        if self._voice_worker_task is None:
            return
        with suppress(asyncio.CancelledError):
            await self._voice_worker_task

    def _cancel_voice_worker(self) -> None:
        self._pipeline.set_cancel_requested(True)
        self._discard_pending_voice_jobs()
        if self._voice_worker_task is not None and not self._voice_worker_task.done():
            self._voice_worker_task.cancel()

    async def _cancel_voice_job(self) -> None:
        """业务 cancel 只停当前 voice job；随后重启常驻 worker 继续服务本 session。"""
        self._cancel_voice_worker()
        if self._voice_worker_task is not None:
            with suppress(asyncio.CancelledError):
                await self._voice_worker_task
        self._voice_busy = False
        self._current_turn_id = None
        self._start_voice_worker()

    def _discard_pending_voice_jobs(self) -> None:
        while not self._voice_jobs.empty():
            with suppress(asyncio.QueueEmpty):
                self._voice_jobs.get_nowait()
                self._voice_jobs.task_done()

    def _is_voice_busy(self) -> bool:
        return self._voice_busy or not self._voice_jobs.empty()

    def _recv_timeout_s(self, idle_timeout_paused: bool | None = None) -> float | None:
        """语音任务执行中暂停连接 idle timeout，避免长 ASR/Agent/TTS 被误杀。"""
        if self._idle_timeout_s is None:
            return None
        paused = self._is_voice_busy() if idle_timeout_paused is None else idle_timeout_paused
        if paused:
            return min(self._idle_timeout_s, _BUSY_RECV_POLL_TIMEOUT_S)
        return self._idle_timeout_s

    async def _voice_worker(self) -> None:
        while True:
            job = await self._voice_jobs.get()
            self._voice_busy = True
            try:
                if job.kind == "audio" and job.audio is not None and job.turn_id is not None:
                    await self._run_audio_turn(job.audio, job.turn_id)
                elif job.kind == "wake":
                    await self._send_wake_turn(trace_id=job.trace_id)
            except asyncio.CancelledError:
                raise
            except Exception as exc:
                _LOG.info("device session voice worker failed", exc_info=True)
                await self._send_error("internal_error", "internal error", turn_id=job.turn_id, trace_id=job.trace_id)
            finally:
                if job.turn_id is not None and self._current_turn_id == job.turn_id:
                    self._current_turn_id = None
                self._voice_busy = False
                self._voice_jobs.task_done()

    async def _submit_wake_turn(self, *, trace_id: str | None) -> None:
        if self._is_voice_busy():
            await self._send_error("voice_pipeline_busy", "voice pipeline is busy", trace_id=trace_id)
            return
        self._voice_jobs.put_nowait(_VoiceJob(kind="wake", trace_id=trace_id))

    async def _run_audio_turn(self, audio: AudioTurnInput, turn_id: str) -> None:
        turn_started = time.monotonic()
        # 阶段 1：ASR 后先做本地控制词路由，控制类文本不进入 Agent/TTS。
        try:
            transcript = await self._pipeline.transcribe_audio(audio)
            _LOG.info(
                "audio turn transcript turn_id=%s asr_ms=%s transcript=%s",
                turn_id,
                _elapsed_ms(turn_started),
                transcript,
            )
            route = route_pre_agent_text(transcript)
            if not route.should_call_agent:
                await self._send_event(
                    "device_control",
                    turn_id=turn_id,
                    trace_id=audio.trace_id,
                    data={
                        "intent_type": route.intent_type,
                        "device_action_hint": route.device_action_hint,
                        "reason": route.reason,
                        "user_text": route.user_text,
                    },
                )
                if route.intent_type == "end_session":
                    # 语音“拜拜/再见”由当前 worker 自己收口，不能取消正在运行的 worker。
                    await self._end_active_session(trace_id=audio.trace_id, best_effort=False, cancel_worker=False)
                    return
                await self._send_turn_done_if_active(turn_id, audio.trace_id, turn_started)
                return

            async def send_chunk(chunk: PipelineAudioChunk) -> None:
                await self._send_chunk_if_active(
                    chunk,
                    turn_id=turn_id,
                    trace_id=audio.trace_id,
                    turn_elapsed_ms=_elapsed_ms(turn_started),
                )

            # 阶段 2：普通文本交给 VoicePipeline；发送细节通过窄回调留在 DeviceSession。
            await self._pipeline.run_text_turn(
                device_id=self.device_id,
                session_id=self._active_session_id or "",
                agent_session_key=self._agent_session_key or "",
                turn_id=turn_id,
                trace_id=audio.trace_id,
                user_text=route.user_text,
                kind="reply",
                agent_hint=route.agent_hint,
                send_chunk=send_chunk,
            )
            await self._send_turn_done_if_active(turn_id, audio.trace_id, turn_started)
        except PipelineError as exc:
            if exc.code == "turn_cancelled" and (self._closed or not self._is_current_turn(turn_id)):
                return
            if exc.code in ("audio_empty_transcript", "audio_noise_transcript"):
                _LOG.info("voice pipeline turn ignored: code=%s message=%s", exc.code, exc.message)
                await self._send_turn_done_if_active(turn_id, audio.trace_id, turn_started)
                return
            _LOG.info("voice pipeline turn failed: code=%s message=%s", exc.code, exc.message)
            await self._send_error(exc.code, exc.message, turn_id=turn_id, trace_id=audio.trace_id)

    async def _send_wake_turn(self, *, trace_id: str | None) -> None:
        if not self._active_session_id or not self._agent_session_key:
            await self._send_error("session_not_started", "session is not started", trace_id=trace_id)
            return
        turn_started = time.monotonic()
        try:
            async def send_chunk(chunk: PipelineAudioChunk) -> None:
                await self._send_chunk_if_active(chunk, turn_id=None, trace_id=trace_id)

            await self._pipeline.run_wake_turn(
                device_id=self.device_id,
                session_id=self._active_session_id,
                agent_session_key=self._agent_session_key,
                trace_id=trace_id,
                send_chunk=send_chunk,
            )
            if not self._closed and self.is_active:
                _LOG.info(
                    "send wake_done session=%s elapsed_ms=%s",
                    self._active_session_id,
                    _elapsed_ms(turn_started),
                )
                await self._send_event(
                    "wake_done",
                    trace_id=trace_id,
                    data={"elapsed_ms": _elapsed_ms(turn_started)},
                )
        except PipelineError as exc:
            if exc.code == "turn_cancelled" and (self._closed or not self.is_active):
                return
            _LOG.info("wake turn failed: code=%s message=%s", exc.code, exc.message)
            await self._send_error(exc.code, exc.message, trace_id=trace_id)

    def _is_current_turn(self, turn_id: str) -> bool:
        return not self._closed and self._current_turn_id == turn_id and self.is_active

    async def _send_chunk_if_active(
        self,
        chunk: PipelineAudioChunk,
        *,
        turn_id: str | None,
        trace_id: str | None,
        turn_elapsed_ms: int | None = None,
    ) -> bool:
        if self._closed or not self.is_active:
            return False
        if turn_id is not None and self._current_turn_id != turn_id:
            return False
        await self._send_audio_chunk(
            chunk,
            turn_id=turn_id,
            trace_id=trace_id,
            turn_elapsed_ms=turn_elapsed_ms,
        )
        return True

    async def _send_turn_done_if_active(self, turn_id: str, trace_id: str | None, turn_started: float) -> None:
        if not self._is_current_turn(turn_id):
            return
        _LOG.info(
            "send turn_done session=%s turn=%s elapsed_ms=%s",
            self._active_session_id,
            turn_id,
            _elapsed_ms(turn_started),
        )
        await self._send_event("turn_done", turn_id=turn_id, trace_id=trace_id)

    async def _send_audio_chunk(
        self,
        chunk: PipelineAudioChunk,
        *,
        turn_id: str | None,
        trace_id: str | None,
        turn_elapsed_ms: int | None = None,
    ) -> None:
        _LOG.info(
            "send audio_chunk session=%s turn=%s chunk_index=%s elapsed_ms=%s bytes_len=%s duration_ms=%s text=%s",
            self._active_session_id,
            turn_id,
            chunk.chunk_index,
            turn_elapsed_ms,
            len(chunk.pcm_bytes),
            chunk.duration_ms,
            chunk.text,
        )
        await self._send_json(
            {
                "type": "audio_chunk",
                "device_id": self.device_id,
                "session_id": self._active_session_id,
                "turn_id": turn_id,
                "trace_id": trace_id,
                "kind": chunk.kind,
                "text": chunk.text,
                "chunk_index": chunk.chunk_index,
                "audio_format": chunk.audio_format,
                "sample_rate": chunk.sample_rate,
                "channels": chunk.channels,
                "bits_per_sample": chunk.bits_per_sample,
                "duration_ms": chunk.duration_ms,
                "bytes_len": len(chunk.pcm_bytes),
            }
        )
        await self._transport.send_binary(chunk.pcm_bytes)

    async def _send_event(
        self,
        event: str,
        *,
        session_id: str | None = None,
        turn_id: str | None = None,
        trace_id: str | None = None,
        data: dict[str, object] | None = None,
    ) -> None:
        await self._send_json(
            {
                "type": "event",
                "event": event,
                "device_id": self.device_id,
                "session_id": self._active_session_id if session_id is None else session_id,
                "turn_id": turn_id,
                "trace_id": trace_id,
                "data": data or {},
            }
        )

    async def _send_error(
        self,
        code: str,
        message: str,
        *,
        session_id: str | None = None,
        turn_id: str | None = None,
        trace_id: str | None = None,
    ) -> None:
        await self._send_json(
            {
                "type": "error",
                "code": code,
                "message": _public_error_message(code, message),
                "device_id": self.device_id,
                "session_id": self._active_session_id if session_id is None else session_id,
                "turn_id": turn_id,
                "trace_id": trace_id,
            }
        )

    async def _send_turn_cancelled(self, *, session_id: str, turn_id: str | None, reason: str, trace_id: str | None) -> None:
        await self._send_json(
            {
                "type": "event",
                "event": "turn_cancelled",
                "device_id": self.device_id,
                "session_id": session_id,
                "turn_id": turn_id,
                "trace_id": trace_id,
                "reason": reason,
            }
        )

    async def _send_disconnect(self, reason: str, *, session_id: str | None) -> None:
        await self._send_json(
            {
                "type": "disconnect",
                "reason": reason,
                "device_id": self.device_id,
                "session_id": session_id,
            }
        )

    async def _send_json(self, payload: dict[str, object]) -> None:
        await self._transport.send_json(_drop_none(payload))

    async def _best_effort(self, action: Awaitable[None]) -> None:
        try:
            await action
        except Exception as exc:
            _LOG.debug("best-effort cleanup send failed: %s", exc)

    async def _drain_rejected_audio_binary(self) -> None:
        """丢弃被拒绝 audio metadata 后紧随的 binary，避免下一轮 JSON 读流错位。"""
        try:
            await asyncio.wait_for(self._transport.recv_binary(), timeout=_REJECTED_AUDIO_DRAIN_TIMEOUT_S)
        except (asyncio.TimeoutError, EOFError, ConnectionError):
            return

    def _audio_upload_info(self, metadata: dict[str, object], audio_bytes: bytes) -> AudioUploadInfo:
        audio_format = _required_str(metadata, "audio_format")
        sample_rate = _required_int(metadata, "sample_rate")
        channels = _required_int(metadata, "channels")
        bits_per_sample = _required_int(metadata, "bits_per_sample")
        self._check_audio_config(audio_format, sample_rate, channels, bits_per_sample)

        actual_bytes = _optional_int(metadata, "actual_bytes")
        if actual_bytes is not None and actual_bytes != len(audio_bytes):
            raise ValueError("actual_bytes does not match binary size")
        return AudioUploadInfo(
            audio_format=audio_format,
            sample_rate=sample_rate,
            channels=channels,
            bits_per_sample=bits_per_sample,
            actual_bytes=actual_bytes if actual_bytes is not None else len(audio_bytes),
            duration_ms=_optional_int(metadata, "duration_ms"),
        )

    def _check_audio_config(self, audio_format: str, sample_rate: int, channels: int, bits_per_sample: int) -> None:
        input_config = self.audio_config.input
        if audio_format != input_config.format:
            raise ValueError("audio_format does not match input audio config")
        if sample_rate != input_config.sample_rate:
            raise ValueError("sample_rate does not match input audio config")
        if channels != input_config.channels:
            raise ValueError("channels does not match input audio config")
        if bits_per_sample != input_config.bits_per_sample:
            raise ValueError("bits_per_sample does not match input audio config")

    def _stream_config_json(self, config: DeviceAudioStreamConfig) -> dict[str, object]:
        return {
            "format": config.format,
            "sample_rate": config.sample_rate,
            "channels": config.channels,
            "bits_per_sample": config.bits_per_sample,
            "gain_db": config.gain_db,
        }


def _trace_id(payload: dict[str, object]) -> str | None:
    value = payload.get("trace_id")
    return value if isinstance(value, str) and value else None


def _optional_valid_str(payload: dict[str, object], name: str) -> str | None:
    value = payload.get(name)
    return value if isinstance(value, str) and value else None


def _required_str(payload: dict[str, object], name: str) -> str:
    value = payload.get(name)
    if not isinstance(value, str) or not value:
        raise ValueError(f"{name} must be a non-empty string")
    return value


def _optional_str(payload: dict[str, object], name: str) -> str | None:
    value = payload.get(name)
    if value is None:
        return None
    if not isinstance(value, str) or not value:
        raise ValueError(f"{name} must be a non-empty string")
    return value


def _cancel_reason(payload: dict[str, object]) -> str:
    try:
        return _optional_str(payload, "reason") or "client_cancel"
    except ValueError:
        return "client_cancel"


def _public_error_message(code: str, message: str) -> str:
    return _PUBLIC_ERROR_MESSAGES.get(code, message)


def _required_int(payload: dict[str, object], name: str) -> int:
    value = payload.get(name)
    if type(value) is not int or value <= 0:
        raise ValueError(f"{name} must be a positive integer")
    return value


def _optional_int(payload: dict[str, object], name: str) -> int | None:
    value = payload.get(name)
    if value is None:
        return None
    if type(value) is not int or value < 0:
        raise ValueError(f"{name} must be a non-negative integer")
    return value


def _drop_none(payload: dict[str, object]) -> dict[str, object]:
    return {key: value for key, value in payload.items() if value is not None}
