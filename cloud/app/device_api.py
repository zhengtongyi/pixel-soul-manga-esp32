from __future__ import annotations

import time
from dataclasses import asdict
from pathlib import Path
from typing import Any

from clients.agent_client import AgentClient, ResourceResolver
from clients.asr_client import AsrClient
from clients.tts_client import TtsClient
from session import (
    SessionAudioRequest,
    SessionEndRequest,
    SessionEventRequest,
    SessionManager,
    SessionStartRequest,
    SessionStatusRequest,
)

from .reply_text_builder import build_reply_text

try:
    from common import DeviceRegistry, TraceArchive
except ModuleNotFoundError:
    from cloud.common import DeviceRegistry, TraceArchive


DEFAULT_USER_ID = "local-user"
DEFAULT_DEVICE_ID = "pixel-soul-001"
DEFAULT_SOURCE = "test"
DEFAULT_TIMEOUT_MS = 120000


class DeviceAudioApp:
    def __init__(
        self,
        session_manager: SessionManager,
        *,
        workspace: str | None = None,
        trace_archive: TraceArchive | None = None,
        device_registry: DeviceRegistry | None = None,
    ):
        self.session_manager = session_manager
        self.workspace = workspace or str(Path(__file__).resolve().parents[2])
        self.trace_archive = trace_archive
        self.device_registry = device_registry

    def health(self) -> dict[str, Any]:
        return {
            "ok": True,
            "status": "ok",
            "version": "1.0.0",
            "service": "pixel-soul-cloud",
        }

    def device_config(self, device_id: str | None = None) -> dict[str, Any]:
        resolved_device_id = device_id or DEFAULT_DEVICE_ID
        if self.device_registry is not None:
            registered = self.device_registry.register_or_update(
                device_id=resolved_device_id,
                negotiated_config=_device_config_payload(resolved_device_id),
                event="config_offer",
            )
            resolved_device_id = str(registered["device_id"])
        return {
            "ok": True,
            "data": _device_config_payload(resolved_device_id),
        }

    def start_session(self, payload: dict[str, Any] | None = None) -> dict[str, Any]:
        payload = dict(payload or {})
        request = SessionStartRequest(
            device_id=_optional_str(payload.get("device_id")) or DEFAULT_DEVICE_ID,
            request_id=_optional_str(payload.get("request_id")),
            client_time_ms=_optional_int(payload.get("client_time_ms")),
            metadata=payload.get("metadata") if isinstance(payload.get("metadata"), dict) else None,
        )
        return self.session_manager.start_session(request)

    def session_status(self, device_id: str | None = None) -> dict[str, Any]:
        return self.session_manager.get_status(SessionStatusRequest(device_id=device_id or DEFAULT_DEVICE_ID))

    def end_session(self, payload: dict[str, Any] | None = None) -> dict[str, Any]:
        payload = dict(payload or {})
        request = SessionEndRequest(
            device_id=_optional_str(payload.get("device_id")) or DEFAULT_DEVICE_ID,
            session_id=_optional_str(payload.get("session_id")) or "",
            reason=_optional_str(payload.get("reason")) or "client_end",
        )
        return self.session_manager.end_session(request)

    def handle_session_event(self, payload: dict[str, Any] | None = None) -> dict[str, Any]:
        payload = dict(payload or {})
        event_type = _optional_str(payload.get("event_type")) or _optional_str(payload.get("type")) or ""
        request = SessionEventRequest(
            device_id=_optional_str(payload.get("device_id")) or DEFAULT_DEVICE_ID,
            session_id=_optional_str(payload.get("session_id")),
            turn_id=_optional_str(payload.get("turn_id")),
            event_type=event_type,
            client_time_ms=_optional_int(payload.get("client_time_ms")),
            metadata=payload.get("metadata") if isinstance(payload.get("metadata"), dict) else None,
        )
        return self.session_manager.handle_event(request)

    def handle_session_audio(self, *, audio_ref: str, metadata: dict[str, Any] | None = None) -> dict[str, Any]:
        metadata = dict(metadata or {})
        session_request = self._build_session_audio_request(audio_ref, metadata)
        if self.device_registry is not None:
            self.device_registry.register_or_update(device_id=session_request.device_id, event="http_session_audio")
        session_response = self.session_manager.handle_audio(session_request)
        response = self._map_session_audio_response(session_response, session_request)
        if self.trace_archive is not None:
            session_data = session_response.get("data") if isinstance(session_response.get("data"), dict) else {}
            trace_dir = self.trace_archive.save_device_audio_trace(
                audio_ref=audio_ref,
                request_metadata=session_request.metadata or {},
                response=response,
                agent_raw_text=_optional_str(session_data.get("agent_summary")),
            )
            if isinstance(response.get("data"), dict):
                response["data"]["trace_dir"] = str(trace_dir)
                if self.device_registry is not None:
                    self.device_registry.export_snapshot(trace_dir / "device_registry.jsonl")
        return response

    def handle_device_audio(self, *, audio_ref: str, metadata: dict[str, Any] | None = None) -> dict[str, Any]:
        metadata = dict(metadata or {})
        session_request = self._build_session_audio_request(audio_ref, metadata)
        if self.device_registry is not None:
            self.device_registry.register_or_update(device_id=session_request.device_id, event="legacy_device_audio")
        session_response = self.session_manager.handle_audio(session_request)
        response = self._map_session_audio_response(session_response, session_request)
        if self.trace_archive is not None:
            session_data = session_response.get("data") if isinstance(session_response.get("data"), dict) else {}
            trace_dir = self.trace_archive.save_device_audio_trace(
                audio_ref=audio_ref,
                request_metadata=session_request.metadata or {},
                response=response,
                agent_raw_text=_optional_str(session_data.get("agent_summary")),
            )
            if isinstance(response.get("data"), dict):
                response["data"]["trace_dir"] = str(trace_dir)
                if self.device_registry is not None:
                    self.device_registry.export_snapshot(trace_dir / "device_registry.jsonl")
        return response

    def _build_session_audio_request(self, audio_ref: str, metadata: dict[str, Any]) -> SessionAudioRequest:
        nested_metadata = metadata.get("metadata")
        if isinstance(nested_metadata, dict):
            merged_metadata = {**nested_metadata, **{k: v for k, v in metadata.items() if k != "metadata"}}
        else:
            merged_metadata = dict(metadata)

        source = merged_metadata.get("source") or DEFAULT_SOURCE
        request_metadata = {**_default_tts_metadata(), **merged_metadata}
        request_metadata["source"] = source

        return SessionAudioRequest(
            audio_ref=audio_ref,
            task=_optional_str(merged_metadata.get("task")),
            workspace=_optional_str(merged_metadata.get("workspace")) or self.workspace,
            user_id=_optional_str(merged_metadata.get("user_id")) or DEFAULT_USER_ID,
            device_id=_optional_str(merged_metadata.get("device_id")) or DEFAULT_DEVICE_ID,
            session_id=_optional_str(merged_metadata.get("session_id")),
            model=_optional_str(merged_metadata.get("model")),
            metadata=request_metadata,
            timeout_ms=_optional_int(merged_metadata.get("timeout_ms")) or DEFAULT_TIMEOUT_MS,
        )

    def _map_session_audio_response(
        self,
        session_response: dict[str, Any],
        request: SessionAudioRequest,
    ) -> dict[str, Any]:
        trace_id = session_response.get("trace_id") or ""
        if session_response.get("ok"):
            data = session_response.get("data") or {}
            timing_ms = _normalize_timing(data.get("timing_ms"))
            reply_text = _optional_str(data.get("reply_text"))
            reply_transform = data.get("reply_transform") if isinstance(data.get("reply_transform"), dict) else None
            if reply_text is None:
                reply_result, reply_build_ms = _build_reply_text_with_timing(
                    _optional_str(data.get("agent_summary")),
                    phase="ok",
                )
                reply_text = reply_result.reply_text
                reply_transform = asdict(reply_result)
                timing_ms["reply_build_ms"] = reply_build_ms
            response_data = {
                "device_id": request.device_id,
                "session_id": data.get("session_id") or request.session_id,
                "turn_id": data.get("turn_id"),
                "state": data.get("cloud_state") or data.get("state") or data.get("status"),
                "cloud_state": data.get("cloud_state") or data.get("state") or data.get("status"),
                "device_state_hint": data.get("device_state_hint"),
                "agent_session_key": data.get("agent_session_key"),
                "hermes_session_id": _hermes_session_id(data),
                "agent_logs_ref": _agent_logs_ref(data),
                "request_id": _optional_str(request.metadata.get("request_id") if request.metadata else None),
                "asr_text": data.get("asr_text") or "",
                "reply_text": reply_text,
                "audio_url": data.get("tts_audio_url") or None,
                "audio_meta": {
                    **_first_tts_audio_meta(data),
                    "duration_ms": _tts_duration_ms(data),
                },
                "timing_ms": timing_ms,
            }
            if data.get("tts_chunks"):
                response_data["tts_chunks"] = data["tts_chunks"]
            if data.get("session_events"):
                response_data["session_events"] = data["session_events"]
            response_data["reply_transform"] = reply_transform or {}
            return {
                "ok": True,
                "trace_id": trace_id,
                "status": data.get("status") or "completed",
                "data": response_data,
            }

        error = session_response.get("error") or {}
        phase = _phase_from_session_error(error)
        reply_result, reply_build_ms = _build_reply_text_with_timing(None, phase=phase)
        return {
            "ok": False,
            "trace_id": trace_id,
            "status": "error",
            "error": {
                "phase": phase,
                "code": error.get("code") or "UNKNOWN_ERROR",
                "message": error.get("message") or "",
                "retryable": bool(error.get("retryable")),
            },
            "data": {
                "device_id": request.device_id,
                "session_id": request.session_id,
                "asr_text": "",
                "reply_text": reply_result.reply_text,
                "audio_url": None,
                "timing_ms": {"reply_build_ms": reply_build_ms},
                "reply_transform": asdict(reply_result),
            },
        }


def create_default_app(
    *,
    config_path: str | Path | None = None,
    workspace: str | None = None,
    trace_archive_dir: str | Path | None = None,
    event_sink: Any = None,
) -> DeviceAudioApp:
    cloud_root = Path(__file__).resolve().parents[1]
    resolver = ResourceResolver(config_path or cloud_root / "configs" / "resources.json")
    agent_client = AgentClient(resolver)
    asr_client = AsrClient(resolver)
    tts_client = TtsClient(resolver)
    archive_dir = trace_archive_dir if trace_archive_dir is not None else cloud_root / "tests" / "app_test"
    registry_path = None
    if trace_archive_dir is not None:
        registry_path = Path(trace_archive_dir) / "_device_registry_runtime.jsonl"
    return DeviceAudioApp(
        SessionManager(agent_client, asr_client=asr_client, tts_client=tts_client, event_sink=event_sink),
        workspace=workspace,
        trace_archive=TraceArchive(archive_dir),
        device_registry=DeviceRegistry(registry_path),
    )


def _phase_from_session_error(error: dict[str, Any]) -> str:
    code = str(error.get("code") or "")
    message = str(error.get("message") or "").lower()
    if code == "ASR_FAILED":
        return "asr_empty" if "empty" in message else "asr_error"
    if code == "AGENT_TIMEOUT":
        return "agent_timeout"
    if code == "AGENT_RUN_FAILED":
        return "agent_error"
    if code == "TTS_FAILED":
        return "tts_error"
    if code == "DEVICE_BUSY":
        return "device_busy"
    if code == "SESSION_NOT_FOUND":
        return "session_not_found"
    if code == "SESSION_EXPIRED":
        return "session_expired"
    if code == "MISSING_RESOURCE":
        return "resource_missing"
    if code == "INVALID_REQUEST":
        return "invalid_request"
    return "unknown_error"


def _device_config_payload(device_id: str) -> dict[str, Any]:
    return {
        "device_id": device_id,
        "persona_name": "Pixel Soul",
        "wake_word": "你好，小智",
        "reply_text_soft_limit": 100,
        "reply_text_rewrite_trigger": 160,
        "audio_format": {
            "format": "pcm_s16le",
            "sample_rate": 16000,
            "channels": 1,
            "bits_per_sample": 16,
            "endian": "little",
            "frame_ms": 20,
            "frame_bytes": 640,
            "requires_frame_alignment": False,
            "requires_sample_alignment": True,
        },
        "transport": {
            "http_control_base": "/v1",
            "ws_media_path": "/v1/ws/media",
            "ws_device_path": "/v1/ws/device",
            "audio_upload_mode": "ws_pcm_full_upload",
            "binary_downlink": True,
            "audio_url_downlink": False,
            "future_audio_streaming": True,
        },
    }


def _normalize_timing(timing: Any) -> dict[str, Any]:
    if not isinstance(timing, dict):
        return {}
    result = dict(timing)
    if "total" not in result and "total_ms" in result:
        result["total"] = result["total_ms"]
    if "asr" not in result and "asr_ms" in result:
        result["asr"] = result["asr_ms"]
    if "agent" not in result and "agent_ms" in result:
        result["agent"] = result["agent_ms"]
    if "tts" not in result and "tts_ms" in result:
        result["tts"] = result["tts_ms"]
    return result


def _tts_duration_ms(data: dict[str, Any]) -> int | None:
    chunks = data.get("tts_chunks")
    if not isinstance(chunks, list):
        return None
    total = 0
    found = False
    for chunk in chunks:
        if isinstance(chunk, dict) and isinstance(chunk.get("duration_ms"), int):
            total += chunk["duration_ms"]
            found = True
    return total if found else None


def _first_tts_audio_meta(data: dict[str, Any]) -> dict[str, Any]:
    chunks = data.get("tts_chunks")
    if isinstance(chunks, list):
        for chunk in chunks:
            if not isinstance(chunk, dict):
                continue
            return {
                "format": chunk.get("audio_format") or data.get("tts_format") or "",
                "sample_rate": chunk.get("sample_rate"),
                "channels": chunk.get("channels"),
                "bits_per_sample": chunk.get("bits_per_sample"),
                "endian": chunk.get("endian"),
                "bytes": chunk.get("bytes"),
            }
    return {
        "format": data.get("tts_format") or "",
        "sample_rate": None,
        "channels": None,
        "bits_per_sample": None,
        "endian": None,
        "bytes": None,
    }


def _build_reply_text_with_timing(agent_raw_text: str | None, *, phase: str):
    t0 = time.monotonic()
    result = build_reply_text(agent_raw_text, phase=phase)
    return result, (time.monotonic() - t0) * 1000


def _hermes_session_id(data: dict[str, Any]) -> str | None:
    timing = data.get("timing_ms")
    if isinstance(timing, dict):
        value = timing.get("hermes_session_id")
        if isinstance(value, str) and value:
            return value
    value = data.get("agent_session_key")
    if isinstance(value, str) and value:
        return value
    return None


def _agent_logs_ref(data: dict[str, Any]) -> str | None:
    timing = data.get("timing_ms")
    if isinstance(timing, dict):
        value = timing.get("agent_logs_ref")
        if isinstance(value, str) and value:
            return value
    return None


def _optional_str(value: Any) -> str | None:
    return value if isinstance(value, str) and value.strip() else None


def _optional_int(value: Any) -> int | None:
    return value if isinstance(value, int) and value > 0 else None


def _default_tts_metadata() -> dict[str, Any]:
    reference_path = _first_existing_path([
        Path("C:/Users/ZTY/Downloads/audio_template.wav"),
        Path("/mnt/c/Users/ZTY/Downloads/audio_template.wav"),
    ])
    metadata: dict[str, Any] = {
        "use_prompt_text": True,
        "prompt_text_input": "你好，小智，咋们明天去哪里玩啊",
    }
    if reference_path is not None:
        metadata["reference_wav_path_input"] = str(reference_path)
    return metadata


def _first_existing_path(candidates: list[Path]) -> Path | None:
    for path in candidates:
        if path.is_file():
            return path
    return None
