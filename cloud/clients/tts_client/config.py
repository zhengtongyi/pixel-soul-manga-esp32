from __future__ import annotations

from clients.agent_client.resolver import ResourceConfigError, ResourceEndpoint
from clients.resource_config import (
    normalized_option,
    require_http_url,
    require_model,
    require_option_string,
    require_protocol,
    require_url_scheme,
    validate_data_spec,
)


COMMON_FORMATS = {
    "mock",
    "http_json",
    "dashscope_multimodal",
    "dashscope_realtime_ws",
    "gradio_tts",
    "mcp_streamable_http",
    "openai_speech",
}


def tts_api_format(endpoint: ResourceEndpoint) -> str:
    return normalized_option(endpoint, "api_format", "mock" if endpoint.backend == "mock" else "http_json")


def validate_tts_endpoint(endpoint: ResourceEndpoint) -> None:
    api_format = tts_api_format(endpoint)
    if api_format not in COMMON_FORMATS:
        raise ResourceConfigError(f"unsupported TTS api_format for {endpoint.resource_id}: {api_format}")

    if api_format == "dashscope_multimodal":
        require_model(endpoint, api_format)
        require_option_string(endpoint, api_format, "api_key_env")
        require_protocol(endpoint, api_format, "http")
        require_http_url(endpoint, api_format)
        return

    if api_format == "dashscope_realtime_ws":
        require_model(endpoint, api_format)
        require_option_string(endpoint, api_format, "api_key_env")
        require_protocol(endpoint, api_format, "websocket")
        require_url_scheme(endpoint, api_format, "wss://")
        return

    if api_format == "gradio_tts":
        require_protocol(endpoint, api_format, "http")
        require_http_url(endpoint, api_format)
        has_run_path = isinstance(endpoint.options.get("run_path"), str) and bool(endpoint.options["run_path"])
        has_call_path = isinstance(endpoint.options.get("call_path"), str) and bool(endpoint.options["call_path"])
        if not has_run_path and not has_call_path:
            raise ResourceConfigError(f"{endpoint.resource_id} gradio_tts requires run_path or call_path")
        cookie_env = endpoint.options.get("cookie_env")
        if cookie_env is not None and (not isinstance(cookie_env, str) or not cookie_env):
            raise ResourceConfigError(f"{endpoint.resource_id} gradio_tts cookie_env must be a non-empty string")
        _validate_gradio_data_spec(endpoint)
        return

    if api_format == "mcp_streamable_http":
        require_protocol(endpoint, api_format, "http")
        require_http_url(endpoint, api_format)
        require_option_string(endpoint, api_format, "mcp_tool_name")
        cookie_env = endpoint.options.get("cookie_env")
        if cookie_env is not None and (not isinstance(cookie_env, str) or not cookie_env):
            raise ResourceConfigError(f"{endpoint.resource_id} mcp_streamable_http cookie_env must be a non-empty string")
        _validate_mcp_data_spec(endpoint)
        return

    if api_format == "openai_speech":
        require_model(endpoint, api_format)
        require_option_string(endpoint, api_format, "api_key_env")
        require_protocol(endpoint, api_format, "http")
        require_http_url(endpoint, api_format)


def _validate_gradio_data_spec(endpoint: ResourceEndpoint) -> None:
    specs = validate_data_spec(
        endpoint,
        context="gradio_tts",
        allowed_kinds={"text", "voice", "format", "model", "metadata", "option", "file"},
        require_text_count=1,
    )

    min_rate = endpoint.options.get("min_prompt_sample_rate")
    if min_rate is not None and (not isinstance(min_rate, int) or min_rate <= 0):
        raise ResourceConfigError(f"{endpoint.resource_id} min_prompt_sample_rate must be a positive integer")

    requires_prompt = endpoint.options.get("requires_prompt_audio")
    if requires_prompt is not None and not isinstance(requires_prompt, bool):
        raise ResourceConfigError(f"{endpoint.resource_id} requires_prompt_audio must be boolean")
    prompt_keys = endpoint.options.get("prompt_audio_keys")
    if prompt_keys is not None:
        if not isinstance(prompt_keys, list) or not all(isinstance(item, str) and item for item in prompt_keys):
            raise ResourceConfigError(f"{endpoint.resource_id} prompt_audio_keys must be a list of strings")
        required_keys = {spec.get("key") for spec in specs if isinstance(spec, dict) and spec.get("kind") == "file" and spec.get("required") is True}
        missing = [key for key in prompt_keys if key not in required_keys]
        if missing:
            raise ResourceConfigError(f"{endpoint.resource_id} prompt_audio_keys must match required file specs: {missing}")


def _validate_mcp_data_spec(endpoint: ResourceEndpoint) -> None:
    validate_data_spec(
        endpoint,
        context="mcp_streamable_http",
        allowed_kinds={"text", "voice", "format", "model", "metadata", "option", "file", "bool", "number"},
        require_text_count=1,
    )
    min_rate = endpoint.options.get("min_prompt_sample_rate")
    if min_rate is not None and (not isinstance(min_rate, int) or min_rate <= 0):
        raise ResourceConfigError(f"{endpoint.resource_id} min_prompt_sample_rate must be a positive integer")

