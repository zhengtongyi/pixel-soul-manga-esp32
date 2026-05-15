from __future__ import annotations

import tempfile
import wave
from dataclasses import dataclass
from pathlib import Path
from typing import Any

from .errors import ASR_INPUT_EMPTY, ASR_UNSUPPORTED_AUDIO_FORMAT, AsrInputError
from .types import AsrRequest

_SUPPORTED_PCM_SAMPLE_RATES = {16000, 24000, 48000}


@dataclass(frozen=True)
class AudioArray:
    samples: Any
    sample_rate: int


class AudioFileContext:
    def __init__(self, path: Path, temp_path: Path | None = None) -> None:
        self.path = path
        self.temp_path = temp_path

    def __enter__(self) -> Path:
        return self.path

    def __exit__(self, exc_type: object, exc: object, tb: object) -> None:
        if self.temp_path is not None:
            self.temp_path.unlink(missing_ok=True)


def validate_audio_source(request_data: AsrRequest, *, provider: str) -> None:
    _resolve_audio_source(request_data, provider=provider)


def validate_pcm16le_metadata(request_data: AsrRequest, *, provider: str) -> None:
    _validate_pcm16le_metadata(request_data, provider=provider)


def materialize_wav_file(request_data: AsrRequest, *, provider: str) -> AudioFileContext:
    audio_path, audio_bytes = _resolve_audio_source(request_data, provider=provider)
    audio_format = _normalized_format(request_data)

    if audio_path is not None:
        if audio_format == "wav":
            return AudioFileContext(audio_path)
        audio_bytes = audio_path.read_bytes()

    if not audio_bytes:
        raise AsrInputError(ASR_INPUT_EMPTY, "ASR audio payload is empty", provider=provider)

    if audio_format == "wav":
        return _write_temp_bytes(audio_bytes, ".wav", provider=provider)
    if audio_format == "pcm_s16le":
        _validate_pcm16le_metadata(request_data, provider=provider)
        return _write_temp_wav(audio_bytes, request_data, provider=provider)

    raise AsrInputError(
        ASR_UNSUPPORTED_AUDIO_FORMAT,
        f"unsupported ASR audio format: {request_data.metadata.audio_format}",
        provider=provider,
    )


def load_float32_mono_audio(request_data: AsrRequest, *, provider: str) -> AudioArray:
    audio_path, audio_bytes = _resolve_audio_source(request_data, provider=provider)
    audio_format = _normalized_format(request_data)

    if audio_path is not None:
        audio_bytes = audio_path.read_bytes()
    if not audio_bytes:
        raise AsrInputError(ASR_INPUT_EMPTY, "ASR audio payload is empty", provider=provider)

    if audio_format == "pcm_s16le":
        _validate_pcm16le_metadata(request_data, provider=provider)
        return AudioArray(
            samples=_pcm16le_to_float32_mono(audio_bytes, provider=provider),
            sample_rate=request_data.metadata.sample_rate,
        )
    if audio_format == "wav":
        return _wav_to_float32_mono(audio_bytes, provider=provider)

    raise AsrInputError(
        ASR_UNSUPPORTED_AUDIO_FORMAT,
        f"unsupported ASR audio format: {request_data.metadata.audio_format}",
        provider=provider,
    )


def _resolve_audio_source(request_data: AsrRequest, *, provider: str) -> tuple[Path | None, bytes | None]:
    if (request_data.audio_path is None) == (request_data.audio_bytes is None):
        raise AsrInputError(
            ASR_INPUT_EMPTY,
            "ASR request must provide exactly one of audio_path or audio_bytes",
            provider=provider,
        )

    if request_data.audio_path is not None:
        path = Path(request_data.audio_path.removeprefix("file://"))
        if not path.is_file():
            raise AsrInputError(
                ASR_INPUT_EMPTY,
                f"ASR audio file not found: {request_data.audio_path}",
                provider=provider,
            )
        return path, None

    audio_bytes = request_data.audio_bytes or b""
    if not audio_bytes:
        raise AsrInputError(ASR_INPUT_EMPTY, "ASR audio_bytes is empty", provider=provider)
    return None, audio_bytes


def _validate_pcm16le_metadata(request_data: AsrRequest, *, provider: str) -> None:
    metadata = request_data.metadata
    audio_format = _normalized_format(request_data)
    if audio_format != "pcm_s16le":
        raise AsrInputError(
            ASR_UNSUPPORTED_AUDIO_FORMAT,
            f"unsupported PCM audio_format: {metadata.audio_format}",
            provider=provider,
        )
    if metadata.sample_rate not in _SUPPORTED_PCM_SAMPLE_RATES:
        raise AsrInputError(
            ASR_UNSUPPORTED_AUDIO_FORMAT,
            f"unsupported PCM sample_rate: {metadata.sample_rate}",
            provider=provider,
        )
    if metadata.channels != 1:
        raise AsrInputError(
            ASR_UNSUPPORTED_AUDIO_FORMAT,
            f"unsupported PCM channels: {metadata.channels}",
            provider=provider,
        )
    if metadata.bits_per_sample != 16:
        raise AsrInputError(
            ASR_UNSUPPORTED_AUDIO_FORMAT,
            f"unsupported PCM bits_per_sample: {metadata.bits_per_sample}",
            provider=provider,
        )


def _write_temp_bytes(audio_bytes: bytes, suffix: str, *, provider: str) -> AudioFileContext:
    fd, temp_name = tempfile.mkstemp(prefix="pixel-soul-asr-", suffix=suffix)
    temp_path = Path(temp_name)
    try:
        with open(fd, "wb") as file_obj:
            file_obj.write(audio_bytes)
    except Exception as exc:
        temp_path.unlink(missing_ok=True)
        raise AsrInputError(ASR_INPUT_EMPTY, "failed to write ASR temp audio file", provider=provider) from exc
    return AudioFileContext(temp_path, temp_path)


def _write_temp_wav(audio_bytes: bytes, request_data: AsrRequest, *, provider: str) -> AudioFileContext:
    fd, temp_name = tempfile.mkstemp(prefix="pixel-soul-asr-", suffix=".wav")
    temp_path = Path(temp_name)
    metadata = request_data.metadata
    try:
        with open(fd, "wb") as file_obj:
            with wave.open(file_obj, "wb") as wav:
                wav.setnchannels(metadata.channels)
                wav.setsampwidth(metadata.bits_per_sample // 8)
                wav.setframerate(metadata.sample_rate)
                wav.writeframes(audio_bytes)
    except AsrInputError:
        temp_path.unlink(missing_ok=True)
        raise
    except Exception as exc:
        temp_path.unlink(missing_ok=True)
        raise AsrInputError(
            ASR_UNSUPPORTED_AUDIO_FORMAT,
            "failed to materialize ASR audio file",
            provider=provider,
            raw={"error": str(exc)},
        ) from exc
    return AudioFileContext(temp_path, temp_path)


def _pcm16le_to_float32_mono(pcm_bytes: bytes, *, provider: str) -> Any:
    try:
        import numpy as np
    except Exception as exc:
        raise AsrInputError(
            ASR_UNSUPPORTED_AUDIO_FORMAT,
            "numpy is required for local ASR PCM conversion",
            provider=provider,
        ) from exc

    if len(pcm_bytes) % 2 != 0:
        raise AsrInputError(ASR_UNSUPPORTED_AUDIO_FORMAT, "PCM payload is not sample aligned", provider=provider)
    audio = np.frombuffer(pcm_bytes, dtype=np.int16).astype(np.float32)
    audio /= 32768.0
    return audio


def _wav_to_float32_mono(wav_bytes: bytes, *, provider: str) -> AudioArray:
    try:
        import io
        import numpy as np
    except Exception as exc:
        raise AsrInputError(
            ASR_UNSUPPORTED_AUDIO_FORMAT,
            "numpy is required for local ASR WAV conversion",
            provider=provider,
        ) from exc

    try:
        with wave.open(io.BytesIO(wav_bytes), "rb") as wav:
            channels = wav.getnchannels()
            sample_rate = wav.getframerate()
            sample_width = wav.getsampwidth()
            frames = wav.readframes(wav.getnframes())
    except wave.Error as exc:
        raise AsrInputError(ASR_UNSUPPORTED_AUDIO_FORMAT, "invalid WAV audio", provider=provider) from exc

    if channels <= 0:
        raise AsrInputError(ASR_UNSUPPORTED_AUDIO_FORMAT, f"unsupported WAV channels: {channels}", provider=provider)
    if sample_width != 2:
        raise AsrInputError(
            ASR_UNSUPPORTED_AUDIO_FORMAT,
            f"unsupported WAV sample_width: {sample_width}",
            provider=provider,
        )

    audio = np.frombuffer(frames, dtype=np.int16).astype(np.float32)
    if channels > 1:
        audio = audio.reshape(-1, channels).mean(axis=1)
    audio /= 32768.0
    return AudioArray(samples=audio, sample_rate=sample_rate)


def _normalized_format(request_data: AsrRequest) -> str:
    return request_data.metadata.audio_format.strip().lower()
