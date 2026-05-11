from __future__ import annotations

import json
import os
from pathlib import Path
from typing import Any

from .client_fun_cosyvoice3_gradio import FunCosyVoice3VoicePreset
from .client_gpt_sovits_api import GptSovitsVoicePreset
from .client_voxcpm2 import VoxCpm2VoicePreset
from .errors import TTS_INVALID_CONFIG, TtsInputError
from .factory import TtsClientConfig, TtsVoicePreset


CONFIG_ENV = "PIXEL_SOUL_TTS_CONFIG"
CONFIG_NAME = "tts_client.config.json"
EXAMPLE_CONFIG_NAME = "tts_client.config.example.json"


def load_tts_client_config(path: str | Path | None = None) -> TtsClientConfig:
    config_path = _resolve_config_path(path)
    payload = _load_json(config_path)
    if not isinstance(payload, dict):
        raise TtsInputError(TTS_INVALID_CONFIG, "TTS config must be a JSON object", provider="config")

    provider = str(payload.get("default_provider") or "voxcpm2").strip()
    providers = payload.get("providers") or {}
    if not isinstance(providers, dict):
        raise TtsInputError(TTS_INVALID_CONFIG, "TTS config providers must be an object", provider="config")

    provider_payload = providers.get(provider) or {}
    if not isinstance(provider_payload, dict):
        raise TtsInputError(TTS_INVALID_CONFIG, f"TTS provider config must be an object: {provider}", provider=provider)

    return TtsClientConfig(
        provider=provider,
        url=_optional_str(provider_payload.get("url")),
        default_voice_id=_optional_str(provider_payload.get("default_voice_id")),
        seed=_optional_int(provider_payload.get("seed")),
        max_text_chars=_optional_int(provider_payload.get("max_text_chars")),
        max_queue_size=_optional_int(provider_payload.get("max_queue_size")),
        timeout_s=_optional_float(provider_payload.get("timeout_s")),
        voices=_load_voice_presets(provider, provider_payload.get("voices"), base_dir=config_path.parent),
        mcp_tool_name=_optional_str(provider_payload.get("mcp_tool_name")),
        default_format=_optional_str(provider_payload.get("default_format")),
        control_instruction=_optional_str(provider_payload.get("control_instruction")),
        use_prompt_text=_optional_bool(provider_payload.get("use_prompt_text")),
        cfg_value=_optional_float(provider_payload.get("cfg_value")),
        do_normalize=_optional_bool(provider_payload.get("do_normalize")),
        denoise=_optional_bool(provider_payload.get("denoise")),
        upload_files=_optional_bool(provider_payload.get("upload_files")),
        min_prompt_sample_rate=_optional_int(provider_payload.get("min_prompt_sample_rate")),
        gpt_path=_optional_str(provider_payload.get("gpt_path")),
        sovits_path=_optional_str(provider_payload.get("sovits_path")),
        model_version=_optional_str(provider_payload.get("model_version")),
        default_text_language=_optional_str(provider_payload.get("default_text_language")),
        top_k=_optional_int(provider_payload.get("top_k")),
        top_p=_optional_float(provider_payload.get("top_p")),
        temperature=_optional_float(provider_payload.get("temperature")),
        speed=_optional_float(provider_payload.get("speed")),
        cut_punc=_optional_str(provider_payload.get("cut_punc")),
        sample_steps=_optional_int(provider_payload.get("sample_steps")),
        if_sr=_optional_bool(provider_payload.get("if_sr")),
    )

def _resolve_config_path(path: str | Path | None) -> Path:
    if path is not None:
        return Path(path)

    env_path = os.environ.get(CONFIG_ENV)
    if env_path:
        return Path(env_path)

    package_dir = Path(__file__).resolve().parent
    config_path = package_dir / CONFIG_NAME
    if config_path.exists():
        return config_path
    return package_dir / EXAMPLE_CONFIG_NAME


def _load_json(path: Path) -> Any:
    if not path.is_file():
        raise TtsInputError(TTS_INVALID_CONFIG, f"TTS config file not found: {path}", provider="config")
    try:
        return json.loads(path.read_text(encoding="utf-8"))
    except json.JSONDecodeError as exc:
        raise TtsInputError(
            TTS_INVALID_CONFIG,
            f"TTS config is not valid JSON: {path}",
            provider="config",
            raw={"error": str(exc)},
        ) from exc


def _load_voice_presets(provider: str, value: Any, *, base_dir: Path) -> dict[str, TtsVoicePreset]:
    if value is None:
        return {}
    if not isinstance(value, dict):
        raise TtsInputError(TTS_INVALID_CONFIG, "TTS config voices must be an object", provider="config")

    provider_key = provider.strip().lower()
    if provider_key in {"voxcpm2", "voxcpm2_mcp", "modelscope-voxcpm2-demo", "modelscope_voxcpm2_demo"}:
        return _load_voxcpm2_voice_presets(value, base_dir=base_dir)
    if provider_key in {"gpt_sovits_api", "gpt-sovits-api", "gpt_sovits", "gpt-sovits"}:
        return _load_gpt_sovits_voice_presets(value, base_dir=base_dir)
    return _load_fun_cosyvoice3_voice_presets(value, base_dir=base_dir)


def _load_fun_cosyvoice3_voice_presets(value: dict[str, Any], *, base_dir: Path) -> dict[str, TtsVoicePreset]:
    voices: dict[str, TtsVoicePreset] = {}
    for voice_id, payload in value.items():
        if not isinstance(payload, dict):
            raise TtsInputError(TTS_INVALID_CONFIG, f"TTS voice config must be an object: {voice_id}", provider="config")
        prompt_wav_path = _required_str(payload.get("prompt_wav_path"), field="prompt_wav_path")
        prompt_text = _optional_str(payload.get("prompt_text"))
        prompt_text_path = _optional_str(payload.get("prompt_text_path"))
        if prompt_text is None and prompt_text_path is not None:
            prompt_text = _resolve_path(prompt_text_path, base_dir=base_dir).read_text(encoding="utf-8").strip()
        if prompt_text is None:
            raise TtsInputError(TTS_INVALID_CONFIG, f"TTS prompt_text is required for voice: {voice_id}", provider="config")
        voice_key = str(voice_id)
        voices[voice_key] = FunCosyVoice3VoicePreset(
            voice_id=voice_key,
            prompt_wav_path=str(_resolve_path(prompt_wav_path, base_dir=base_dir)),
            prompt_text=prompt_text,
        )
    return voices


def _load_voxcpm2_voice_presets(value: dict[str, Any], *, base_dir: Path) -> dict[str, TtsVoicePreset]:
    voices: dict[str, TtsVoicePreset] = {}
    for voice_id, payload in value.items():
        if not isinstance(payload, dict):
            raise TtsInputError(TTS_INVALID_CONFIG, f"TTS voice config must be an object: {voice_id}", provider="config")
        prompt_text = _optional_str(payload.get("prompt_text"))
        prompt_text_path = _optional_str(payload.get("prompt_text_path"))
        if prompt_text is None and prompt_text_path is not None:
            prompt_text = _resolve_path(prompt_text_path, base_dir=base_dir).read_text(encoding="utf-8").strip()
        reference_wav_path = _optional_str(payload.get("reference_wav_path"))
        if reference_wav_path is not None:
            reference_wav_path = str(_resolve_path(reference_wav_path, base_dir=base_dir))
        voice_key = str(voice_id)
        voices[voice_key] = VoxCpm2VoicePreset(
            voice_id=voice_key,
            reference_wav_path=reference_wav_path,
            reference_wav_url=_optional_str(payload.get("reference_wav_url")),
            prompt_text=prompt_text,
        )
    return voices


def _load_gpt_sovits_voice_presets(value: dict[str, Any], *, base_dir: Path) -> dict[str, TtsVoicePreset]:
    voices: dict[str, TtsVoicePreset] = {}
    for voice_id, payload in value.items():
        if not isinstance(payload, dict):
            raise TtsInputError(TTS_INVALID_CONFIG, f"TTS voice config must be an object: {voice_id}", provider="config")
        refer_wav_path = _required_str(payload.get("refer_wav_path"), field="refer_wav_path")
        prompt_text = _optional_str(payload.get("prompt_text"))
        prompt_text_path = _optional_str(payload.get("prompt_text_path"))
        if prompt_text is None and prompt_text_path is not None:
            prompt_text = _resolve_path(prompt_text_path, base_dir=base_dir).read_text(encoding="utf-8").strip()
        if prompt_text is None or not prompt_text.strip():
            raise TtsInputError(TTS_INVALID_CONFIG, f"TTS prompt_text is required for voice: {voice_id}", provider="config")
        voice_key = str(voice_id)
        voices[voice_key] = GptSovitsVoicePreset(
            voice_id=voice_key,
            refer_wav_path=str(_resolve_path(refer_wav_path, base_dir=base_dir)),
            prompt_text=prompt_text,
            prompt_language=_optional_str(payload.get("prompt_language")) or "zh",
        )
    return voices


def _resolve_path(value: str, *, base_dir: Path) -> Path:
    path = Path(value)
    if path.is_absolute():
        return path
    return base_dir / path


def _required_str(value: Any, *, field: str) -> str:
    result = _optional_str(value)
    if result is None or not result.strip():
        raise TtsInputError(TTS_INVALID_CONFIG, f"TTS config string field is required: {field}", provider="config")
    return result


def _optional_str(value: Any) -> str | None:
    if value is None:
        return None
    return str(value)


def _optional_int(value: Any) -> int | None:
    if value is None:
        return None
    try:
        return int(value)
    except (TypeError, ValueError) as exc:
        raise TtsInputError(TTS_INVALID_CONFIG, f"TTS config integer field is invalid: {value}", provider="config") from exc


def _optional_float(value: Any) -> float | None:
    if value is None:
        return None
    try:
        return float(value)
    except (TypeError, ValueError) as exc:
        raise TtsInputError(TTS_INVALID_CONFIG, f"TTS config float field is invalid: {value}", provider="config") from exc


def _optional_bool(value: Any) -> bool | None:
    if value is None:
        return None
    if isinstance(value, bool):
        return value
    if isinstance(value, str):
        normalized = value.strip().lower()
        if normalized in {"true", "1", "yes", "y"}:
            return True
        if normalized in {"false", "0", "no", "n"}:
            return False
    if isinstance(value, (int, float)):
        return bool(value)
    raise TtsInputError(TTS_INVALID_CONFIG, f"TTS config bool field is invalid: {value}", provider="config")
