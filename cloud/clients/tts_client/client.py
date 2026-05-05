from __future__ import annotations

from typing import Any

from clients.agent_client.resolver import ResourceEndpoint, ResourceResolver

from .config import tts_api_format, validate_tts_endpoint
from .requests.factory import TtsRequestTool, create_request_tools
from .types import TtsSynthesisResult


class TtsClient:
    def __init__(
        self,
        resolver: ResourceResolver,
        *,
        resource_id: str | None = None,
        model: str | None = None,
        timeout_ms: int | None = None,
        voice: str | None = None,
        format: str = "mp3",
        metadata: dict[str, Any] | None = None,
    ):
        self.resolver = resolver
        self.endpoint = resolver.resolve("tts", resource_id)
        validate_tts_endpoint(self.endpoint)
        self.request_tool = self._create_request_tool(self.endpoint)
        self.model = model or self.endpoint.model
        self.timeout_ms = timeout_ms or self.endpoint.timeout_ms
        self.voice = voice
        self.format = format
        self.metadata = metadata

    def synthesize(
        self,
        text: str,
        *,
        voice: str | None = None,
        format: str | None = None,
        model: str | None = None,
        timeout_ms: int | None = None,
        metadata: dict[str, Any] | None = None,
    ) -> TtsSynthesisResult:
        payload: dict[str, Any] = {
            "text": text,
            "timeout_ms": timeout_ms or self.timeout_ms,
        }
        effective_model = model or self.model
        if effective_model:
            payload["model"] = effective_model
        effective_voice = voice or self.voice or self.endpoint.options.get("default_voice")
        if isinstance(effective_voice, str) and effective_voice:
            payload["voice"] = effective_voice
        effective_format = format or self.format or self.endpoint.options.get("default_format")
        if isinstance(effective_format, str) and effective_format:
            payload["format"] = effective_format
        effective_metadata = metadata or self.metadata
        if effective_metadata:
            payload["metadata"] = effective_metadata

        return self.request_tool.run(self.endpoint, payload)

    @staticmethod
    def _create_request_tool(endpoint: ResourceEndpoint) -> TtsRequestTool:
        api_format = tts_api_format(endpoint)
        tool = create_request_tools().get(api_format)
        if tool is None:
            raise RuntimeError(f"unsupported TTS api_format: {api_format or '<missing>'}")
        return tool
