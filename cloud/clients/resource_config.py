from __future__ import annotations

from typing import Any

from clients.agent_client.resolver import ResourceConfigError, ResourceEndpoint


def normalized_option(endpoint: ResourceEndpoint, key: str, default: str | None = None) -> str:
    value = endpoint.options.get(key)
    if not isinstance(value, str) or not value:
        value = default
    return value.lower().replace("-", "_") if isinstance(value, str) else ""


def require_model(endpoint: ResourceEndpoint, context: str) -> None:
    if not endpoint.model:
        raise ResourceConfigError(f"{endpoint.resource_id} {context} requires model")


def require_option_string(endpoint: ResourceEndpoint, context: str, key: str) -> None:
    value = endpoint.options.get(key)
    if not isinstance(value, str) or not value:
        raise ResourceConfigError(f"{endpoint.resource_id} {context} requires {key}")


def require_protocol(endpoint: ResourceEndpoint, context: str, expected: str) -> None:
    if endpoint.protocol != expected:
        raise ResourceConfigError(f"{endpoint.resource_id} {context} protocol must be {expected}")


def require_http_url(endpoint: ResourceEndpoint, context: str) -> None:
    if not endpoint.url.startswith(("http://", "https://")):
        raise ResourceConfigError(f"{endpoint.resource_id} {context} url must start with http:// or https://")


def require_url_scheme(endpoint: ResourceEndpoint, context: str, scheme: str) -> None:
    if not endpoint.url.startswith(scheme):
        raise ResourceConfigError(f"{endpoint.resource_id} {context} url must start with {scheme}")


def validate_data_spec(
    endpoint: ResourceEndpoint,
    *,
    context: str,
    allowed_kinds: set[str],
    require_text_count: int | None = None,
    require_file_count: int | None = None,
) -> list[dict[str, Any]]:
    specs = endpoint.options.get("data_spec")
    if not isinstance(specs, list) or not specs:
        raise ResourceConfigError(f"{endpoint.resource_id} {context} requires non-empty data_spec")

    normalized: list[dict[str, Any]] = []
    text_count = 0
    file_count = 0
    for index, spec in enumerate(specs):
        if not isinstance(spec, dict):
            raise ResourceConfigError(f"{endpoint.resource_id} data_spec[{index}] must be an object")
        kind = spec.get("kind")
        if kind not in allowed_kinds:
            raise ResourceConfigError(f"{endpoint.resource_id} data_spec[{index}] has unsupported kind: {kind}")
        if kind == "text":
            text_count += 1
        if kind == "file":
            file_count += 1
        if kind in {"metadata", "option", "file"} and "key" in spec and not isinstance(spec["key"], str):
            raise ResourceConfigError(f"{endpoint.resource_id} data_spec[{index}].key must be a string")
        if kind == "file" and spec.get("required") is True and not isinstance(spec.get("key"), str):
            raise ResourceConfigError(f"{endpoint.resource_id} required file spec must define key")
        normalized.append(spec)

    if require_text_count is not None and text_count != require_text_count:
        raise ResourceConfigError(f"{endpoint.resource_id} {context} data_spec must contain exactly {require_text_count} text item")
    if require_file_count is not None and file_count != require_file_count:
        raise ResourceConfigError(f"{endpoint.resource_id} {context} data_spec must contain exactly {require_file_count} file item")

    data_type = endpoint.options.get("data_type")
    if data_type is not None and (not isinstance(data_type, list) or len(data_type) != len(specs)):
        raise ResourceConfigError(f"{endpoint.resource_id} data_type length must match data_spec length")
    return normalized
