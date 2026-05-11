from __future__ import annotations

import json
import shutil
from datetime import datetime, timedelta
from pathlib import Path
from typing import Any

from .hermes_export import HermesSessionExporter


DEFAULT_LOG_ROOT = Path(__file__).resolve().parent / "logs"


class TraceArchive:
    def __init__(
        self,
        root: str | Path | None = None,
        *,
        hermes_exporter: HermesSessionExporter | None = None,
    ):
        self.root = Path(root) if root is not None else DEFAULT_LOG_ROOT
        self.hermes_exporter = hermes_exporter or HermesSessionExporter()

    def save_device_audio_trace(
        self,
        *,
        audio_ref: str,
        request_metadata: dict[str, Any],
        response: dict[str, Any],
        agent_raw_text: str | None = None,
    ) -> Path:
        trace_id = str(response.get("trace_id") or "trace_unknown")
        created_at = datetime.now().astimezone()
        trace_dir = self.root / f"{_timestamp(created_at)}_{_safe_name(trace_id)}"
        trace_dir.mkdir(parents=True, exist_ok=True)

        _write_json(trace_dir / "request.json", {
            "audio_ref": audio_ref,
            "metadata": request_metadata,
        })
        _write_json(trace_dir / "response.json", response)

        data = response.get("data") if isinstance(response.get("data"), dict) else {}
        error = response.get("error") if isinstance(response.get("error"), dict) else {}
        _write_text(trace_dir / "asr.txt", str(data.get("asr_text") or ""))
        _write_text(trace_dir / "agent_raw.txt", agent_raw_text or str(data.get("agent_raw_text") or ""))
        _write_text(trace_dir / "reply_text.txt", str(data.get("reply_text") or ""))
        _write_json(trace_dir / "reply_transform.json", data.get("reply_transform") or {})
        _write_json(trace_dir / "timing.json", data.get("timing_ms") or {})
        _write_jsonl(trace_dir / "session_events.jsonl", _normalize_session_events(data.get("session_events")))
        _copy_tts_originals(data, trace_dir)
        _write_events(trace_dir, created_at, audio_ref, response, data)
        _write_hermes_session(trace_dir, data, self.hermes_exporter)
        _write_text(trace_dir / "summary.md", _summary(response, data, error))
        _copy_input_audio(audio_ref, trace_dir)
        return trace_dir


def _summary(response: dict[str, Any], data: dict[str, Any], error: dict[str, Any]) -> str:
    lines = [
        f"trace_id: {response.get('trace_id') or ''}",
        f"device_id: {data.get('device_id') or ''}",
        f"session_id: {data.get('session_id') or ''}",
        f"hermes_session_id: {data.get('hermes_session_id') or ''}",
        f"request_id: {data.get('request_id') or ''}",
        "",
        f"asr_text: {data.get('asr_text') or ''}",
        f"reply_text: {data.get('reply_text') or ''}",
        f"agent_raw_saved: {'yes' if (data.get('agent_raw_text') or data.get('reply_text')) else 'see agent_raw.txt'}",
        "",
        f"status: {response.get('status') or ''}",
        f"error_phase: {error.get('phase') or ''}",
        f"error_code: {error.get('code') or ''}",
        "",
        f"audio_url: {data.get('audio_url') or ''}",
        "",
        "result:",
        "ok" if response.get("ok") else "error",
    ]
    return "\n".join(lines) + "\n"


def _copy_input_audio(audio_ref: str, trace_dir: Path) -> None:
    source = audio_ref
    if source.startswith("file://"):
        source = source[7:]
    path = Path(source)
    if not path.is_file():
        return
    suffix = path.suffix or ".wav"
    shutil.copyfile(path, trace_dir / f"input{suffix}")


def _copy_tts_originals(data: dict[str, Any], trace_dir: Path) -> None:
    chunks = data.get("tts_chunks")
    if not isinstance(chunks, list):
        return
    for index, chunk in enumerate(chunks, start=1):
        if not isinstance(chunk, dict):
            continue
        source = str(chunk.get("tts_original_path") or "")
        if not source:
            continue
        path = Path(source)
        if not path.is_file():
            continue
        target = trace_dir / f"tts_original_seq{index}{path.suffix or '.wav'}"
        shutil.copyfile(path, target)


def _write_hermes_session(
    trace_dir: Path,
    data: dict[str, Any],
    exporter: HermesSessionExporter,
) -> None:
    hermes_session_id = data.get("hermes_session_id")
    logs_ref = data.get("agent_logs_ref")
    if not hermes_session_id and not logs_ref:
        return
    result = exporter.import_export(
        hermes_session_id=hermes_session_id if isinstance(hermes_session_id, str) else None,
        output_path=trace_dir / "hermes_session.jsonl",
    )
    _write_json(trace_dir / "hermes_session_import.json", result.__dict__)
    if result.status == "imported":
        return
    if isinstance(logs_ref, str) and logs_ref:
        _write_json(trace_dir / "agent_session_ref.json", {
            "logs_ref": logs_ref,
            "hermes_session_id": hermes_session_id,
            "note": "This is not a Hermes transcript export. Use hermes_session.jsonl only when import status is imported.",
        })
    if result.status == "missing":
        _write_json(trace_dir / "hermes_session_missing.json", {
            "hermes_session_id": hermes_session_id,
            "message": result.message,
        })


def _write_events(
    trace_dir: Path,
    created_at: datetime,
    audio_ref: str,
    response: dict[str, Any],
    data: dict[str, Any],
) -> None:
    timing = data.get("timing_ms") if isinstance(data.get("timing_ms"), dict) else {}
    events = [
        _event(created_at, 0.0, "device_request", "request", "system", f"audio_ref={audio_ref}"),
    ]

    asr_ms = _number(timing.get("asr_ms") or timing.get("asr"))
    agent_ms = _number(timing.get("agent_ms") or timing.get("agent"))
    reply_build_ms = _number(timing.get("reply_build_ms"))
    total_ms = _number(timing.get("total_ms") or timing.get("total"))
    tts_ms = _number(timing.get("tts_ms") or timing.get("tts"))

    asr_offset = asr_ms or 0.0
    agent_offset = asr_offset + (agent_ms or 0.0)
    reply_offset = agent_offset + (reply_build_ms or 0.0)
    total_offset = total_ms if total_ms is not None else reply_offset + (tts_ms or 0.0)

    if data.get("asr_text"):
        events.append(_event(created_at, asr_offset, "asr_result", "asr", "user", str(data.get("asr_text"))))
    if data.get("reply_text"):
        events.append(_event(created_at, agent_offset, "agent_reply", "thinking", "assistant", str(data.get("reply_text"))))
    if data.get("reply_transform"):
        events.append(_event(
            created_at,
            reply_offset,
            "reply_text_builder",
            "reply_build",
            "system",
            json.dumps(data.get("reply_transform"), ensure_ascii=False),
        ))

    chunks = data.get("tts_chunks")
    if isinstance(chunks, list):
        for index, chunk in enumerate(chunks, start=1):
            if not isinstance(chunk, dict):
                continue
            text = str(chunk.get("text") or "")
            audio_url = str(chunk.get("audio_url") or "")
            pcm_bytes = chunk.get("bytes")
            events.append(_event(
                created_at,
                total_offset,
                "tts_chunk_begin",
                "tts",
                "tool",
                f"chunk={index}; text={text}; audio_url={audio_url}; format={chunk.get('format') or ''}; pcm_bytes={pcm_bytes}",
            ))

    for event in _normalize_session_events(data.get("session_events")):
        event_type = str(event.get("type") or "session_event")
        event_data = event.get("data") if isinstance(event.get("data"), dict) else {}
        events.append(_event(
            created_at,
            total_offset,
            f"websocket_media_event:{event_type}",
            str(event_data.get("phase") or event_data.get("state") or event_type),
            "system",
            json.dumps(event, ensure_ascii=False),
        ))

    events.append(_event(
        created_at,
        total_offset,
        "device_response",
        str(response.get("status") or ""),
        "system",
        f"ok={bool(response.get('ok'))}; status={response.get('status') or ''}; audio_url={data.get('audio_url') or ''}",
    ))
    _write_jsonl(trace_dir / "events.jsonl", events)


def _event(created_at: datetime, offset_ms: float, event: str, phase: str, role: str, text: str) -> dict[str, Any]:
    ts = created_at + timedelta(milliseconds=offset_ms)
    return {
        "event": event,
        "ts": ts.isoformat(timespec="milliseconds"),
        "offset_ms": offset_ms,
        "phase": phase,
        "role": role,
        "text": text,
    }


def _number(value: Any) -> float | None:
    if isinstance(value, (int, float)):
        return float(value)
    return None


def _write_json(path: Path, payload: Any) -> None:
    path.write_text(json.dumps(payload, ensure_ascii=False, indent=2), encoding="utf-8")


def _write_jsonl(path: Path, records: list[dict[str, Any]]) -> None:
    path.write_text(
        "".join(json.dumps(record, ensure_ascii=False) + "\n" for record in records),
        encoding="utf-8",
    )


def _write_text(path: Path, text: str) -> None:
    path.write_text(text, encoding="utf-8")


def _normalize_session_events(value: Any) -> list[dict[str, Any]]:
    if not isinstance(value, list):
        return []
    return [event for event in value if isinstance(event, dict)]


def _timestamp(value: datetime) -> str:
    return value.strftime("%Y%m%d_%H%M%S_%f")


def _safe_name(value: str) -> str:
    return "".join(ch if ch.isalnum() or ch in "-_" else "_" for ch in value) or "trace_unknown"
