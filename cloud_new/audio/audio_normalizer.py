from __future__ import annotations

import audioop
import io
import wave
from dataclasses import dataclass
from pathlib import Path

from cloud_new.clients.tts_client.errors import TTS_INVALID_CONFIG, TTS_OUTPUT_EMPTY, TTS_PROVIDER_ERROR, TtsInputError, TtsProviderError
from cloud_new.clients.tts_client.types import TtsAudioRef


@dataclass(frozen=True)
class NormalizedAudio:
    bytes_data: bytes
    format: str
    sample_rate: int
    channels: int
    bit_depth: int
    duration_ms: int | None = None
    source_format: str | None = None
    source_sample_rate: int | None = None
    source_channels: int | None = None
    source_bit_depth: int | None = None


def normalize_tts_audio(
    audio_ref: TtsAudioRef,
    *,
    target_format: str = "pcm_s16le",
    target_sample_rate: int = 16000,
    target_channels: int = 1,
) -> NormalizedAudio:
    if target_format != "pcm_s16le":
        raise TtsInputError(TTS_INVALID_CONFIG, f"unsupported target audio format: {target_format}")
    if target_sample_rate <= 0:
        raise TtsInputError(TTS_INVALID_CONFIG, "target_sample_rate must be positive")
    if target_channels != 1:
        raise TtsInputError(TTS_INVALID_CONFIG, "only mono target audio is supported")

    source_format = _normalize_format(audio_ref)
    if source_format == "wav":
        source = _decode_wav(audio_ref)
    elif source_format == "pcm_s16le":
        source = _decode_pcm_s16le(audio_ref)
    else:
        raise TtsInputError(TTS_INVALID_CONFIG, f"unsupported source audio format: {source_format}")

    pcm = source.pcm_s16le
    if source.channels == 2:
        pcm = audioop.tomono(pcm, 2, 0.5, 0.5)
    elif source.channels != 1:
        raise TtsInputError(TTS_INVALID_CONFIG, f"unsupported source channel count: {source.channels}")

    if source.sample_rate != target_sample_rate:
        pcm, _ = audioop.ratecv(pcm, 2, 1, source.sample_rate, target_sample_rate, None)

    duration_ms = int(len(pcm) / 2 * 1000 / target_sample_rate) if target_sample_rate else None
    return NormalizedAudio(
        bytes_data=pcm,
        format="pcm_s16le",
        sample_rate=target_sample_rate,
        channels=1,
        bit_depth=16,
        duration_ms=duration_ms,
        source_format=source.format,
        source_sample_rate=source.sample_rate,
        source_channels=source.channels,
        source_bit_depth=source.bit_depth,
    )


@dataclass(frozen=True)
class _DecodedAudio:
    pcm_s16le: bytes
    format: str
    sample_rate: int
    channels: int
    bit_depth: int


def _normalize_format(audio_ref: TtsAudioRef) -> str:
    value = (audio_ref.format or "").strip().lower()
    if value in {"wav", "wave", "audio/wav", "x-wav"}:
        return "wav"
    if value in {"pcm", "pcm_s16le", "s16le", "raw"}:
        return "pcm_s16le"
    if audio_ref.path and Path(audio_ref.path).suffix.lower() == ".wav":
        return "wav"
    if audio_ref.mime_type and "wav" in audio_ref.mime_type.lower():
        return "wav"
    return value or "unknown"


def _decode_wav(audio_ref: TtsAudioRef) -> _DecodedAudio:
    data = _read_audio_bytes(audio_ref)
    try:
        with wave.open(io.BytesIO(data), "rb") as wav:
            channels = wav.getnchannels()
            sample_width = wav.getsampwidth()
            sample_rate = wav.getframerate()
            frames = wav.readframes(wav.getnframes())
    except wave.Error as exc:
        raise TtsProviderError(TTS_PROVIDER_ERROR, f"failed to decode WAV audio: {exc}") from exc

    if sample_width == 2:
        pcm = frames
    elif sample_width == 1:
        pcm = audioop.lin2lin(frames, 1, 2)
        pcm = audioop.bias(pcm, 2, -32768)
    elif sample_width in {3, 4}:
        pcm = audioop.lin2lin(frames, sample_width, 2)
    else:
        raise TtsInputError(TTS_INVALID_CONFIG, f"unsupported WAV bit depth: {sample_width * 8}")

    return _DecodedAudio(
        pcm_s16le=pcm,
        format="wav",
        sample_rate=sample_rate,
        channels=channels,
        bit_depth=sample_width * 8,
    )


def _decode_pcm_s16le(audio_ref: TtsAudioRef) -> _DecodedAudio:
    data = _read_audio_bytes(audio_ref)
    if len(data) == 0:
        raise TtsProviderError(TTS_OUTPUT_EMPTY, "PCM audio is empty")
    if len(data) % 2 != 0:
        raise TtsInputError(TTS_INVALID_CONFIG, "PCM s16le byte length must be even")
    sample_rate = audio_ref.sample_rate or 16000
    channels = audio_ref.channels or 1
    return _DecodedAudio(
        pcm_s16le=data,
        format="pcm_s16le",
        sample_rate=sample_rate,
        channels=channels,
        bit_depth=16,
    )


def _read_audio_bytes(audio_ref: TtsAudioRef) -> bytes:
    if audio_ref.bytes_data is not None:
        if len(audio_ref.bytes_data) == 0:
            raise TtsProviderError(TTS_OUTPUT_EMPTY, "TTS audio bytes are empty")
        return audio_ref.bytes_data
    if audio_ref.path:
        path = Path(audio_ref.path)
        if not path.is_file():
            raise TtsProviderError(TTS_OUTPUT_EMPTY, f"TTS audio path not found: {path}")
        data = path.read_bytes()
        if len(data) == 0:
            raise TtsProviderError(TTS_OUTPUT_EMPTY, f"TTS audio file is empty: {path}")
        return data
    raise TtsProviderError(TTS_OUTPUT_EMPTY, "TTS audio must include bytes_data or path")
