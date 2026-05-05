from __future__ import annotations

from typing import Any

from clients.agent_client.resolver import ResourceEndpoint, ResourceResolver

from .config import asr_api_format, validate_asr_endpoint
from .requests.factory import AsrRequestTool, create_request_tools
from .types import AsrTranscriptionResult


class AsrClient:
    def __init__(
        self,
        resolver: ResourceResolver,
        *,
        resource_id: str | None = None,
        model: str | None = None,
        timeout_ms: int | None = None,
        language: str | None = None,
        metadata: dict[str, Any] | None = None,
    ):
        self.resolver = resolver
        self.endpoint = resolver.resolve("asr", resource_id)
        validate_asr_endpoint(self.endpoint)
        self.request_tool = self._create_request_tool(self.endpoint)
        self.model = model or self.endpoint.model
        self.timeout_ms = timeout_ms or self.endpoint.timeout_ms
        self.language = language
        self.metadata = metadata

    def transcribe(
        self,
        audio_ref: str,
        *,
        language: str | None = None,
        model: str | None = None,
        timeout_ms: int | None = None,
        metadata: dict[str, Any] | None = None,
    ) -> AsrTranscriptionResult:
        payload: dict[str, Any] = {
            "audio_ref": audio_ref,
            "timeout_ms": timeout_ms or self.timeout_ms,
        }
        effective_model = model or self.model
        if effective_model:
            payload["model"] = effective_model
        effective_language = language or self.language
        if effective_language:
            payload["language"] = effective_language
        effective_metadata = metadata or self.metadata
        if effective_metadata:
            payload["metadata"] = effective_metadata

        return self.request_tool.run(self.endpoint, payload)

    @staticmethod
    def _create_request_tool(endpoint: ResourceEndpoint) -> AsrRequestTool:
        api_format = asr_api_format(endpoint)
        tool = create_request_tools().get(api_format)
        if tool is None:
            raise RuntimeError(f"unsupported ASR api_format: {api_format or '<missing>'}")
        return tool
