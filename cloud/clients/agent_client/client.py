from __future__ import annotations

from collections.abc import Generator
from typing import Any

from .config import agent_backend, validate_agent_endpoint
from .requests.factory import AgentRequestTool, create_request_tools
from .resolver import ResourceEndpoint, ResourceResolver
from .types import AgentRunResult


class AgentClient:
    def __init__(
        self,
        resolver: ResourceResolver,
        *,
        resource_id: str | None = None,
        model: str | None = None,
        timeout_ms: int | None = None,
        metadata: dict[str, Any] | None = None,
    ):
        self.resolver = resolver
        self.endpoint = resolver.resolve("agent", resource_id)
        validate_agent_endpoint(self.endpoint)
        self.request_tool = self._create_request_tool(self.endpoint)

        self.model = model or self.endpoint.model
        self.timeout_ms = timeout_ms or self.endpoint.timeout_ms
        self.metadata = metadata

    def run(
        self,
        task: str,
        workspace: str,
        *,
        mode: str = "oneshot",
        model: str | None = None,
        resource_id: str | None = None,
        timeout_ms: int | None = None,
        user_id: str | None = None,
        device_id: str | None = None,
        session_id: str | None = None,
        agent_session_key: str | None = None,
        metadata: dict[str, Any] | None = None,
    ) -> AgentRunResult:
        endpoint, request_tool = self._resolve_request(resource_id)
        effective_timeout_ms = timeout_ms or (self.timeout_ms if resource_id is None else endpoint.timeout_ms)
        payload: dict[str, Any] = {
            "task": task,
            "workspace": workspace,
            "mode": mode,
            "timeout_ms": effective_timeout_ms,
        }
        effective_model = model or (self.model if resource_id is None else endpoint.model)
        if effective_model:
            payload["model"] = effective_model
        if user_id:
            payload["user_id"] = user_id
        if device_id:
            payload["device_id"] = device_id
        if session_id:
            payload["session_id"] = session_id
        if agent_session_key:
            payload["agent_session_key"] = agent_session_key
        effective_metadata = metadata or self.metadata
        if effective_metadata:
            payload["metadata"] = effective_metadata

        return request_tool.run(endpoint, payload)

    def run_streaming(
        self,
        task: str,
        workspace: str,
        *,
        mode: str = "session",
        model: str | None = None,
        timeout_ms: int | None = None,
        user_id: str | None = None,
        device_id: str | None = None,
        session_id: str | None = None,
        agent_session_key: str | None = None,
        metadata: dict[str, Any] | None = None,
    ) -> Generator[dict[str, Any], None, None]:
        endpoint, request_tool = self._resolve_request(None)
        effective_timeout_ms = timeout_ms or self.timeout_ms
        payload: dict[str, Any] = {
            "task": task,
            "workspace": workspace,
            "mode": mode,
            "timeout_ms": effective_timeout_ms,
        }
        effective_model = model or self.model
        if effective_model:
            payload["model"] = effective_model
        if user_id:
            payload["user_id"] = user_id
        if device_id:
            payload["device_id"] = device_id
        if session_id:
            payload["session_id"] = session_id
        if agent_session_key:
            payload["agent_session_key"] = agent_session_key
        effective_metadata = metadata or self.metadata
        if effective_metadata:
            payload["metadata"] = effective_metadata

        stream_method = getattr(request_tool, "run_streaming", None)
        if stream_method is None:
            # fallback: non-streaming response as single chunk
            result = request_tool.run(endpoint, payload)
            yield {"delta": result.summary, "first_token_ms": None}
            yield {"done": True, "full_text": result.summary, "first_token_ms": None}
            return
        yield from stream_method(endpoint, payload)

    def _resolve_request(self, resource_id: str | None) -> tuple[ResourceEndpoint, AgentRequestTool]:
        if resource_id is None or resource_id == self.endpoint.resource_id:
            return self.endpoint, self.request_tool
        endpoint = self.resolver.resolve("agent", resource_id)
        validate_agent_endpoint(endpoint)
        return endpoint, self._create_request_tool(endpoint)

    @staticmethod
    def _create_request_tool(endpoint: ResourceEndpoint) -> AgentRequestTool:
        backend = agent_backend(endpoint)
        tool = create_request_tools().get(backend)
        if tool is None:
            raise RuntimeError(f"unsupported Agent backend: {backend or '<missing>'}")
        return tool
