from __future__ import annotations

from .errors import TTS_INPUT_EMPTY, TTS_INVALID_CONFIG, TTS_TEXT_TOO_LONG, TtsInputError
from .types import TtsAudioRef, TtsOutputConfig, TtsRequest


def validate_tts_request(request: TtsRequest, *, provider: str, max_text_chars: int | None = None) -> None:
    if not isinstance(request.text, str) or not request.text.strip():
        raise TtsInputError(TTS_INPUT_EMPTY, "TTS text must be a non-empty string", provider=provider)
    if max_text_chars is not None and len(request.text) > max_text_chars:
        raise TtsInputError(
            TTS_TEXT_TOO_LONG,
            f"TTS text length exceeds provider limit: {len(request.text)} > {max_text_chars}",
            provider=provider,
    )
    validate_output_config(request.output, provider=provider)
    if request.voice.prompt_audio_bytes:
        raise TtsInputError(
            TTS_INVALID_CONFIG,
            "TTS prompt_audio_bytes is not supported yet; use a configured voice_id preset",
            provider=provider,
        )


def validate_output_config(output: TtsOutputConfig, *, provider: str) -> None:
    mode = (output.mode or "").strip().lower()
    if mode not in {"bytes", "file"}:
        raise TtsInputError(TTS_INVALID_CONFIG, f"unsupported TTS output mode: {output.mode}", provider=provider)
    preferred_format = output.preferred_format.strip().lower() if output.preferred_format else None
    if preferred_format not in {None, "wav"}:
        raise TtsInputError(
            TTS_INVALID_CONFIG,
            f"unsupported TTS preferred_format: {output.preferred_format}",
            provider=provider,
        )
    if mode == "file" and not output.output_dir:
        raise TtsInputError(TTS_INVALID_CONFIG, "TTS output_dir is required when output mode is file", provider=provider)


def validate_audio_ref(audio: TtsAudioRef, *, provider: str) -> None:
    has_bytes = audio.bytes_data is not None and len(audio.bytes_data) > 0
    has_path = bool(audio.path)
    if has_path:
        from pathlib import Path

        path = Path(audio.path or "")
        has_path = path.is_file() and path.stat().st_size > 0
    if not has_bytes and not has_path:
        from .errors import TTS_OUTPUT_EMPTY, TtsProviderError

        raise TtsProviderError(TTS_OUTPUT_EMPTY, "TTS provider returned empty audio", provider=provider)
