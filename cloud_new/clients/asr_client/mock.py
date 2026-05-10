from __future__ import annotations

import asyncio
from typing import Any

from .audio_input import validate_audio_source, validate_pcm16le_metadata
from .errors import ASR_PROVIDER_ERROR, ASR_PROVIDER_TIMEOUT, AsrProviderError, AsrTimeoutError
from .time_utils import now_ms
from .types import AsrProviderInfo, AsrRequest, AsrResult, AsrTiming


class MockAsrClient:
    def __init__(
        self,
        transcript: str = "hello",
        *,
        latency_ms: int = 0,
        should_fail: bool = False,
        error_code: str | None = None,
        error_message: str | None = None,
        timeout: bool = False,
        provider_raw: dict[str, Any] | None = None,
    ) -> None:
        self.transcript = transcript
        self.latency_ms = latency_ms
        self.should_fail = should_fail
        self.error_code = error_code
        self.error_message = error_message
        self.timeout = timeout
        self.provider_raw = provider_raw
        self.requests: list[AsrRequest] = []

    async def transcribe(self, request: AsrRequest) -> AsrResult:
        validate_audio_source(request, provider="mock")
        validate_pcm16le_metadata(request, provider="mock")
        self.requests.append(request)
        started_at_ms = now_ms()
        if self.latency_ms > 0:
            await asyncio.sleep(self.latency_ms / 1000)

        if self.timeout:
            raise AsrTimeoutError(
                self.error_code or ASR_PROVIDER_TIMEOUT,
                self.error_message or "Mock ASR timeout",
                provider="mock",
            )
        if self.should_fail:
            raise AsrProviderError(
                self.error_code or ASR_PROVIDER_ERROR,
                self.error_message or "Mock ASR provider error",
                provider="mock",
            )

        ended_at_ms = now_ms()
        return AsrResult(
            transcript=self.transcript,
            segments=[],
            confidence=None,
            timing=AsrTiming(
                started_at_ms=started_at_ms,
                ended_at_ms=ended_at_ms,
                latency_ms=ended_at_ms - started_at_ms,
                provider_latency_ms=self.latency_ms,
            ),
            provider_info=AsrProviderInfo(
                provider="mock",
                model="mock-asr",
                request_id=None,
                raw={"trace_id": request.trace_id, **(self.provider_raw or {})},
            ),
        )
