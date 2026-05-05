from __future__ import annotations

from typing import Any, Protocol

from clients.agent_client.resolver import ResourceEndpoint

from ..types import AsrTranscriptionResult
from .gradio_asr_request import GradioAsrRequest
from .mock_request import MockRequest
from .openai_chat_request import OpenAiChatRequest
from .qwen3_gradio_request import Qwen3GradioRequest


class AsrRequestTool(Protocol):
    api_format: str

    def run(self, endpoint: ResourceEndpoint, payload: dict[str, Any]) -> AsrTranscriptionResult:
        ...


def create_request_tools() -> dict[str, AsrRequestTool]:
    tools: list[AsrRequestTool] = [
        MockRequest(),
        OpenAiChatRequest(),
        Qwen3GradioRequest(),
        GradioAsrRequest(),
    ]
    return {tool.api_format: tool for tool in tools}
