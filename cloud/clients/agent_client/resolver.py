from __future__ import annotations

import json
from dataclasses import dataclass
from pathlib import Path
from typing import Any


class ResourceConfigError(ValueError):
    pass


class ResourceNotFoundError(KeyError):
    pass


@dataclass(frozen=True)
class ResourceEndpoint:
    resource_type: str
    resource_id: str
    url: str
    timeout_ms: int
    backend: str | None
    protocol: str
    model: str | None
    options: dict[str, Any]


class ResourceResolver:
    def __init__(self, config_path: str | Path):
        self.config_path = Path(config_path)
        self._config = self._load_config(self.config_path)

    def resolve(self, resource_type: str, resource_id: str | None = None) -> ResourceEndpoint:
        # Central lookup point: Orchestrator only receives URLs, never vendor details.
        resources = self._config.get("resources")
        if not isinstance(resources, dict):
            raise ResourceConfigError("resources must be an object")

        group = resources.get(resource_type)
        if not isinstance(group, dict):
            raise ResourceNotFoundError(f"resource type not found: {resource_type}")

        selected_id = resource_id or group.get("default")
        if not isinstance(selected_id, str) or not selected_id:
            raise ResourceConfigError(f"default resource is missing for type: {resource_type}")

        items = group.get("items")
        if not isinstance(items, dict):
            raise ResourceConfigError(f"items must be an object for type: {resource_type}")

        item = items.get(selected_id)
        if not isinstance(item, dict):
            raise ResourceNotFoundError(f"resource not found: {resource_type}/{selected_id}")

        url = item.get("url")
        if not isinstance(url, str) or not url:
            raise ResourceConfigError(f"url is missing for resource: {resource_type}/{selected_id}")

        timeout_ms = item.get("timeout_ms", 30000)
        if not isinstance(timeout_ms, int) or timeout_ms <= 0:
            raise ResourceConfigError(f"timeout_ms must be a positive integer for resource: {resource_type}/{selected_id}")

        backend = item.get("backend")
        if backend is not None and (not isinstance(backend, str) or not backend):
            raise ResourceConfigError(f"backend must be a non-empty string for resource: {resource_type}/{selected_id}")

        protocol = item.get("protocol", "http")
        if not isinstance(protocol, str) or not protocol:
            raise ResourceConfigError(f"protocol must be a non-empty string for resource: {resource_type}/{selected_id}")

        model = item.get("model")
        if model is not None and (not isinstance(model, str) or not model):
            raise ResourceConfigError(f"model must be a non-empty string for resource: {resource_type}/{selected_id}")

        options = {key: value for key, value in item.items() if key not in {"url", "timeout_ms", "backend", "protocol", "model"}}
        return ResourceEndpoint(resource_type, selected_id, url, timeout_ms, backend, protocol, model, options)

    @staticmethod
    def _load_config(config_path: Path) -> dict[str, Any]:
        try:
            return json.loads(config_path.read_text(encoding="utf-8"))
        except FileNotFoundError as exc:
            raise ResourceConfigError(f"resource config not found: {config_path}") from exc
        except json.JSONDecodeError as exc:
            raise ResourceConfigError(f"resource config must be JSON-compatible YAML: {config_path}") from exc
