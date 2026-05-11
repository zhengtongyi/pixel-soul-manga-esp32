from __future__ import annotations

from typing import Any


class TtsError(Exception):
    def __init__(
        self,
        code: str,
        message: str,
        *,
        provider: str | None = None,
        raw: Any | None = None,
    ) -> None:
        super().__init__(message)
        self.code = code
        self.message = message
        self.provider = provider
        self.raw = raw


class TtsInputError(TtsError):
    pass


class TtsProviderError(TtsError):
    pass


class TtsTimeoutError(TtsError):
    pass


TTS_INVALID_CONFIG = "tts_invalid_config"
TTS_INPUT_EMPTY = "tts_input_empty"
TTS_TEXT_TOO_LONG = "tts_text_too_long"
TTS_UNSUPPORTED_PROVIDER = "tts_unsupported_provider"
TTS_PROVIDER_BUSY = "tts_provider_busy"
TTS_PROVIDER_ERROR = "tts_provider_error"
TTS_CLIENT_CLOSED = "tts_client_closed"
TTS_OUTPUT_EMPTY = "tts_output_empty"
TTS_TIMEOUT = "tts_timeout"
