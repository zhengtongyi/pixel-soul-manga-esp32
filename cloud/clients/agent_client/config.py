from __future__ import annotations

from clients.resource_config import require_http_url, require_protocol, require_url_scheme

from .resolver import ResourceConfigError, ResourceEndpoint


COMMON_BACKENDS = {
    "mock",
    "hermes",
    "openclaw",
    "http_json",
}


def agent_backend(endpoint: ResourceEndpoint) -> str:
    if isinstance(endpoint.backend, str) and endpoint.backend:
        return endpoint.backend.lower().replace("-", "_")
    return "mock" if endpoint.url.startswith("mock://") else "http_json"


def validate_agent_endpoint(endpoint: ResourceEndpoint) -> None:
    backend = agent_backend(endpoint)
    if backend not in COMMON_BACKENDS:
        raise ResourceConfigError(f"unsupported Agent backend for {endpoint.resource_id}: {backend}")

    if backend == "mock":
        require_url_scheme(endpoint, backend, "mock://")
        return

    require_protocol(endpoint, backend, "http")
    require_http_url(endpoint, backend)
