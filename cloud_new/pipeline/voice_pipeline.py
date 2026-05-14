from __future__ import annotations

import asyncio
from collections.abc import Awaitable, Callable
from dataclasses import dataclass

from cloud_new.audio import normalize_tts_audio
from cloud_new.clients.agent_client import AgentClient, AgentClientError, AgentRequest, AgentRequestMetadata
from cloud_new.clients.asr_client import ASR_PROVIDER_BUSY, AsrAudioMetadata, AsrClient, AsrError, AsrRequest
from cloud_new.clients.tts_client import (
    TTS_PROVIDER_BUSY,
    TtsClient,
    TtsError,
    TtsOutputConfig,
    TtsRequest,
    TtsRequestMetadata,
    TtsVoiceConfig,
)
from cloud_new.pipeline.types import AudioTurnInput


_SENTENCE_ENDINGS = set("。！？!?；;.")


@dataclass(frozen=True)
class VoicePipelineConfig:
    """语音流水线的设备输出约束，保持和固件播放格式一致。"""

    target_audio_format: str = "pcm_s16le"
    target_sample_rate: int = 16000
    target_channels: int = 1
    min_sentence_chars: int = 6
    max_sentence_chars: int = 80
    warmup_user_text: str = "用户已唤醒，请给一句简短问候。"


@dataclass(frozen=True)
class PipelineAudioChunk:
    """一段可播放 PCM 和它对应的文本，是 VoicePipeline 的最小音频 SDU。"""

    kind: str
    text: str
    chunk_index: int
    pcm_bytes: bytes
    audio_format: str
    sample_rate: int
    channels: int
    bits_per_sample: int
    duration_ms: int | None = None


ChunkSender = Callable[[PipelineAudioChunk], Awaitable[None]]


class PipelineError(Exception):
    def __init__(self, code: str, message: str) -> None:
        super().__init__(message)
        self.code = code
        self.message = message


class VoicePipeline:
    """串行编排 ASR、Agent stream 和 TTS，生成 chunk 后立即交给上层发送。"""

    def __init__(
        self,
        *,
        asr_client: AsrClient,
        agent_client: AgentClient,
        tts_client: TtsClient,
        config: VoicePipelineConfig | None = None,
    ) -> None:
        self._asr_client = asr_client
        self._agent_client = agent_client
        self._tts_client = tts_client
        self._config = config or VoicePipelineConfig()
        self._cancel_requested = False

    def set_cancel_requested(self, cancel_requested: bool = True) -> None:
        self._cancel_requested = cancel_requested

    async def transcribe_audio(self, audio: AudioTurnInput) -> str:
        try:
            asr_result = await self._asr_client.transcribe(self._build_asr_request(audio))
        except asyncio.CancelledError:
            raise
        except AsrError as exc:
            code = ASR_PROVIDER_BUSY if exc.code == ASR_PROVIDER_BUSY else "asr_failed"
            raise PipelineError(code, exc.message) from exc
        except Exception as exc:
            raise PipelineError("internal_error", str(exc)) from exc

        transcript = asr_result.transcript.strip()
        if not transcript:
            raise PipelineError("audio_empty_transcript", "ASR returned empty transcript")
        return transcript

    async def run_text_turn(
        self,
        *,
        device_id: str,
        session_id: str,
        agent_session_key: str,
        user_text: str,
        kind: str,
        send_chunk: ChunkSender,
        turn_id: str | None = None,
        trace_id: str | None = None,
        agent_hint: str | None = None,
    ) -> None:
        try:
            self._cancel_requested = False
            request = self._build_agent_request(
                user_text=user_text,
                device_id=device_id,
                session_id=session_id,
                agent_session_key=agent_session_key,
                turn_id=turn_id,
                trace_id=trace_id,
                agent_hint=agent_hint,
            )
            sentence_chars: list[str] = []
            emitted_chunks = 0

            # Agent delta 粒度不稳定；句子一旦 ready 就立刻 TTS，不等待 full_text。
            async for agent_event in self._agent_client.stream(request):
                self._raise_if_cancelled()
                if agent_event.event_type == "delta":
                    sentences = self._sentences_from_delta(agent_event.delta or "", sentence_chars)
                elif agent_event.event_type == "done":
                    sentence = self._flush_sentence(sentence_chars)
                    sentences = [sentence] if sentence else []
                else:
                    continue

                for sentence in sentences:
                    self._raise_if_cancelled()
                    emitted_chunks += 1
                    chunk = await self._synthesize_sentence_to_pcm(
                        device_id=device_id,
                        session_id=session_id,
                        turn_id=turn_id,
                        trace_id=trace_id,
                        text=sentence,
                        kind=kind,
                        chunk_index=emitted_chunks,
                    )
                    self._raise_if_cancelled()
                    await send_chunk(chunk)

            if emitted_chunks == 0:
                raise PipelineError("agent_empty_reply", "Agent returned empty reply")
        except asyncio.CancelledError:
            raise
        except AgentClientError as exc:
            raise PipelineError("agent_failed", exc.message) from exc
        except PipelineError:
            raise
        except Exception as exc:
            raise PipelineError("internal_error", str(exc)) from exc

    async def run_wake_turn(
        self,
        *,
        device_id: str,
        session_id: str,
        agent_session_key: str,
        trace_id: str | None = None,
        send_chunk: ChunkSender,
    ) -> None:
        await self.run_text_turn(
            device_id=device_id,
            session_id=session_id,
            agent_session_key=agent_session_key,
            turn_id=None,
            trace_id=trace_id,
            user_text=self._config.warmup_user_text,
            kind="wake_greeting",
            agent_hint="用户刚刚唤醒设备，请用一句简短问候回应。",
            send_chunk=send_chunk,
        )

    def _build_asr_request(self, audio: AudioTurnInput) -> AsrRequest:
        upload = audio.upload
        return AsrRequest(
            metadata=AsrAudioMetadata(
                audio_format=upload.audio_format,
                sample_rate=upload.sample_rate,
                channels=upload.channels,
                bits_per_sample=upload.bits_per_sample,
                duration_ms=upload.duration_ms,
                bytes_len=upload.actual_bytes if upload.actual_bytes is not None else len(audio.audio),
            ),
            audio_bytes=audio.audio,
            trace_id=audio.trace_id,
        )

    def _build_agent_request(
        self,
        *,
        user_text: str,
        device_id: str,
        session_id: str,
        agent_session_key: str,
        turn_id: str | None,
        trace_id: str | None,
        agent_hint: str | None = None,
    ) -> AgentRequest:
        return AgentRequest(
            user_text=user_text,
            metadata=AgentRequestMetadata(
                device_id=device_id,
                session_id=session_id,
                turn_id=turn_id,
                agent_session_key=agent_session_key,
                trace_id=trace_id,
            ),
            agent_hint=agent_hint,
        )

    def _sentences_from_delta(self, delta: str, sentence_chars: list[str]) -> list[str]:
        sentences: list[str] = []
        for char in delta:
            sentence_chars.append(char)
            if self._is_sentence_ready(sentence_chars, char):
                sentence = self._flush_sentence(sentence_chars)
                if sentence:
                    sentences.append(sentence)
        return sentences

    def _is_sentence_ready(self, sentence_chars: list[str], latest_char: str) -> bool:
        text_len = len("".join(sentence_chars).strip())
        if text_len >= self._config.max_sentence_chars:
            return True
        return latest_char in _SENTENCE_ENDINGS and text_len >= self._config.min_sentence_chars

    def _flush_sentence(self, sentence_chars: list[str]) -> str | None:
        sentence = "".join(sentence_chars).strip()
        sentence_chars.clear()
        return sentence or None

    def _raise_if_cancelled(self) -> None:
        if self._cancel_requested:
            raise PipelineError("turn_cancelled", "Voice pipeline turn was cancelled")

    async def _synthesize_sentence_to_pcm(
        self,
        *,
        device_id: str,
        session_id: str,
        turn_id: str | None,
        trace_id: str | None,
        text: str,
        kind: str,
        chunk_index: int,
    ) -> PipelineAudioChunk:
        # 阶段 1：请求 provider 生成原始音频，TTS client 不知道设备 PCM 协议。
        try:
            tts_result = await self._tts_client.synthesize(
                TtsRequest(
                    text=text,
                    voice=TtsVoiceConfig(),
                    output=TtsOutputConfig(mode="bytes", preferred_format="wav"),
                    trace_id=trace_id,
                    metadata=TtsRequestMetadata(
                        session_id=session_id,
                        turn_id=turn_id,
                        device_id=device_id,
                        text_len=len(text),
                    ),
                )
            )
        except TtsError as exc:
            code = TTS_PROVIDER_BUSY if exc.code == TTS_PROVIDER_BUSY else "tts_failed"
            raise PipelineError(code, exc.message) from exc

        # 阶段 2：统一转为设备可播 PCM。
        try:
            normalized = normalize_tts_audio(
                tts_result.audio,
                target_format=self._config.target_audio_format,
                target_sample_rate=self._config.target_sample_rate,
                target_channels=self._config.target_channels,
            )
        except Exception as exc:
            raise PipelineError("audio_normalize_failed", str(exc)) from exc

        return PipelineAudioChunk(
            kind=kind,
            text=text,
            chunk_index=chunk_index,
            pcm_bytes=normalized.bytes_data,
            audio_format=normalized.format,
            sample_rate=normalized.sample_rate,
            channels=normalized.channels,
            bits_per_sample=normalized.bit_depth,
            duration_ms=normalized.duration_ms,
        )
