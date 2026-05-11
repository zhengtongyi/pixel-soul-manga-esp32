from __future__ import annotations

from typing import Any


class AsrError(Exception):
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


class AsrInputError(AsrError):
    pass


class AsrProviderError(AsrError):
    pass


class AsrTimeoutError(AsrError):
    pass


ASR_INPUT_EMPTY = "asr_input_empty"
ASR_INVALID_CONFIG = "asr_invalid_config"
ASR_UNSUPPORTED_AUDIO_FORMAT = "asr_unsupported_audio_format"
ASR_UNSUPPORTED_PROVIDER = "asr_unsupported_provider"
ASR_PROVIDER_BUSY = "asr_provider_busy"
ASR_CLIENT_CLOSED = "asr_client_closed"
ASR_PROVIDER_TIMEOUT = "asr_provider_timeout"
ASR_PROVIDER_ERROR = "asr_provider_error"
ASR_PARSE_ERROR = "asr_parse_error"
