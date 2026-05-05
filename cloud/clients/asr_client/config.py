from __future__ import annotations

from clients.agent_client.resolver import ResourceConfigError, ResourceEndpoint
from clients.resource_config import (
    normalized_option,
    require_http_url,
    require_model,
    require_option_string,
    require_protocol,
    validate_data_spec,
)


COMMON_FORMATS = {
    "mock",
    "openai_chat",
    "qwen3_gradio",
    "gradio_asr",
}


def asr_api_format(endpoint: ResourceEndpoint) -> str:
    return normalized_option(endpoint, "api_format", "mock" if endpoint.url.startswith("mock://") else "openai_chat")


def validate_asr_endpoint(endpoint: ResourceEndpoint) -> None:
    api_format = asr_api_format(endpoint)
    if api_format not in COMMON_FORMATS:
        raise ResourceConfigError(f"unsupported ASR api_format for {endpoint.resource_id}: {api_format}")

    if api_format == "mock":
        return

    if api_format == "openai_chat":
        require_model(endpoint, api_format)
        require_option_string(endpoint, api_format, "api_key_env")
        require_protocol(endpoint, api_format, "http")
        require_http_url(endpoint, api_format)
        return

    if api_format == "qwen3_gradio":
        require_model(endpoint, api_format)
        _validate_gradio_paths(endpoint, api_format)
        return

    if api_format == "gradio_asr":
        _validate_gradio_paths(endpoint, api_format)
        specs = endpoint.options.get("data_spec")
        if specs is not None:
            validate_data_spec(
                endpoint,
                context=api_format,
                allowed_kinds={"file", "model", "language", "metadata", "option"},
                require_file_count=1,
            )


def _validate_gradio_paths(endpoint: ResourceEndpoint, api_format: str) -> None:
    require_protocol(endpoint, api_format, "http")
    require_http_url(endpoint, api_format)
    require_option_string(endpoint, api_format, "upload_path")
    require_option_string(endpoint, api_format, "run_path")
