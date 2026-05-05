from __future__ import annotations

from typing import Any, Protocol

from clients.agent_client.resolver import ResourceEndpoint

from ..types import TtsSynthesisResult
from .dashscope_multimodal_request import DashScopeMultimodalRequest
from .dashscope_realtime_ws_request import DashScopeRealtimeWsRequest
from .gradio_tts_request import GradioTtsRequest
from .http_json_request import HttpJsonRequest
from .mcp_streamable_http_request import McpStreamableHttpRequest
from .mock_request import MockRequest
from .openai_speech_request import OpenAiSpeechRequest


class TtsRequestTool(Protocol):
    api_format: str

    def run(self, endpoint: ResourceEndpoint, payload: dict[str, Any]) -> TtsSynthesisResult:
        ...


def create_request_tools() -> dict[str, TtsRequestTool]:
    tools: list[TtsRequestTool] = [
        MockRequest(),
        HttpJsonRequest(),
        OpenAiSpeechRequest(),
        DashScopeMultimodalRequest(),
        DashScopeRealtimeWsRequest(),
        GradioTtsRequest(),
        McpStreamableHttpRequest(),
    ]
    return {tool.api_format: tool for tool in tools}
