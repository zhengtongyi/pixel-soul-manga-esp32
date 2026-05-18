from __future__ import annotations

import io
import json
import platform
import shutil
import subprocess
import time
import wave
from datetime import datetime, timezone
from pathlib import Path
from typing import Any


RECORD_ROOT = Path(__file__).resolve().parent / "record" / "v0.6" / "scenarios"


def now_ms() -> int:
    return time.time_ns() // 1_000_000


def make_run_id() -> str:
    return datetime.now().strftime("run_%Y%m%d_%H%M%S")


def pcm_bytes_to_wav_bytes(*, pcm_bytes: bytes, sample_rate: int, channels: int, bits_per_sample: int) -> bytes:
    if bits_per_sample % 8 != 0:
        raise ValueError("bits_per_sample must be a multiple of 8")
    buffer = io.BytesIO()
    with wave.open(buffer, "wb") as wav_file:
        wav_file.setnchannels(channels)
        wav_file.setsampwidth(bits_per_sample // 8)
        wav_file.setframerate(sample_rate)
        wav_file.writeframes(pcm_bytes)
    return buffer.getvalue()


class ScenarioRecorder:
    """每个场景一个独立 run 目录，统一记录经过、事件和真实产物。"""

    def __init__(self, scenario_id: str) -> None:
        self.scenario_id = scenario_id
        self.run_id = make_run_id()
        self.run_dir = RECORD_ROOT / scenario_id / self.run_id
        self.artifacts_dir = self.run_dir / "artifacts"
        self.started_at_ms = now_ms()
        self._timing_cases: list[dict[str, Any]] = []
        self._real_calls: list[dict[str, Any]] = []
        self._inputs: dict[str, Any] = {}
        self._outputs: dict[str, Any] = {}
        self.run_dir.mkdir(parents=True, exist_ok=True)
        self.artifacts_dir.mkdir(parents=True, exist_ok=True)
        self.event("suite", "suite_started")
        self.log("INFO", f"scenario started scenario_id={scenario_id} run_id={self.run_id}")

    def event(self, case_id: str, event: str, **data: Any) -> None:
        payload = {"ts_ms": now_ms(), "case_id": case_id, "event": event, **data}
        with (self.run_dir / "events.jsonl").open("a", encoding="utf-8") as file_obj:
            file_obj.write(json.dumps(payload, ensure_ascii=False) + "\n")

    def log(self, level: str, message: str) -> None:
        stamp = datetime.now(timezone.utc).astimezone().isoformat(timespec="milliseconds")
        with (self.run_dir / "raw.log").open("a", encoding="utf-8") as file_obj:
            file_obj.write(f"[{stamp}] [{level}] {message}\n")

    def write_case(self, case_id: str, payload: dict[str, Any]) -> None:
        self.write_json(f"{case_id}.json", payload)

    def write_json(self, name: str | Path, payload: dict[str, Any]) -> Path:
        path = self._resolve_path(name)
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(json.dumps(payload, ensure_ascii=False, indent=2), encoding="utf-8")
        return path

    def write_text(self, name: str | Path, text: str) -> Path:
        path = self._resolve_path(name)
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8")
        return path

    def write_bytes(self, name: str | Path, content: bytes) -> Path:
        path = self._resolve_path(name)
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(content)
        return path

    def write_artifact_json(self, name: str, payload: dict[str, Any]) -> Path:
        return self.write_json(Path("artifacts") / name, payload)

    def write_artifact_text(self, name: str, text: str) -> Path:
        return self.write_text(Path("artifacts") / name, text)

    def write_artifact_bytes(self, name: str, content: bytes) -> Path:
        return self.write_bytes(Path("artifacts") / name, content)

    def record_input(self, payload: dict[str, Any]) -> None:
        self._inputs.update(payload)

    def record_output(self, payload: dict[str, Any]) -> None:
        self._outputs.update(payload)

    def record_timing(self, payload: dict[str, Any]) -> None:
        self._timing_cases.append(payload)

    def record_real_call(self, payload: dict[str, Any]) -> None:
        self._real_calls.append(payload)

    def export_hermes_session(
        self,
        session_id: str,
        *,
        source: str = "api_server",
        attempts: int = 5,
        retry_delay_s: float = 1.0,
    ) -> dict[str, Any]:
        hermes = shutil.which("hermes")
        if hermes is None:
            raise AssertionError("hermes CLI not found in PATH")

        output_path = self.artifacts_dir / "hermes_session_export.jsonl"
        command = [hermes, "sessions", "export", "--source", source, "--session-id", session_id, str(output_path)]
        last_error: AssertionError | None = None

        # Hermes 写入会话记录存在短暂延迟；smoke 记录允许短重试，但最终仍严格失败。
        for attempt in range(1, attempts + 1):
            proc = subprocess.run(command, capture_output=True, text=True)
            exported_bytes = output_path.stat().st_size if output_path.exists() else 0
            meta = {
                "command": command,
                "source": source,
                "session_id": session_id,
                "attempt": attempt,
                "attempts": attempts,
                "returncode": proc.returncode,
                "stdout": proc.stdout,
                "stderr": proc.stderr,
                "exported_path": str(output_path),
                "exported_bytes": exported_bytes,
                "exported": proc.returncode == 0 and exported_bytes > 0,
            }
            self.write_artifact_json("hermes_session_export.meta.json", meta)

            try:
                records = _read_hermes_export_records(output_path, session_id, proc.returncode, proc.stderr)
                message_summary = _summarize_session_messages(records)
                if message_summary["message_count"] <= 0:
                    raise AssertionError(f"hermes sessions export contains no messages for session_id={session_id}")
                if not message_summary["has_user_message"] or not message_summary["has_assistant_message"]:
                    raise AssertionError(f"hermes sessions export must contain user and assistant messages for session_id={session_id}")

                meta.update(message_summary)
                meta["record_count"] = len(records)
                self.write_artifact_json("hermes_session_export.meta.json", meta)
                return {
                    "output_path": str(output_path),
                    "meta_path": str(self.artifacts_dir / "hermes_session_export.meta.json"),
                    "records": records,
                }
            except AssertionError as exc:
                last_error = exc
                if attempt < attempts:
                    time.sleep(retry_delay_s)

        assert last_error is not None
        raise last_error

    def finalize(
        self,
        *,
        result: str,
        report_lines: list[str] | None = None,
        summary_extra: dict[str, Any] | None = None,
    ) -> None:
        ended_at_ms = now_ms()
        summary = {
            "scenario_id": self.scenario_id,
            "run_id": self.run_id,
            "suite": "cloud_new/scenarios",
            "started_at_ms": self.started_at_ms,
            "ended_at_ms": ended_at_ms,
            "duration_ms": ended_at_ms - self.started_at_ms,
            "python_version": platform.python_version(),
            "platform": platform.platform(),
            "result": result,
            "event_count": self._count_events(),
            "artifact_count": self._count_artifacts(),
        }
        if summary_extra:
            summary.update(summary_extra)
        self.write_json("summary.json", summary)
        self.write_json("timing.json", {"suite": "cloud_new/scenarios", "cases": self._timing_cases})
        self.write_json("real_calls.json", {"calls": self._real_calls})
        if self._inputs:
            self.write_json("inputs.json", self._inputs)
        if self._outputs:
            self.write_json("outputs.json", self._outputs)
        if report_lines is not None:
            self.write_text("scenario_report.md", "\n".join(report_lines).rstrip() + "\n")
        self.event("suite", "suite_finished", result=result)
        self.log("INFO", f"scenario finished scenario_id={self.scenario_id} run_id={self.run_id} result={result}")
        self._refresh_latest()

    def _count_events(self) -> int:
        events_path = self.run_dir / "events.jsonl"
        if not events_path.exists():
            return 0
        return sum(1 for line in events_path.read_text(encoding="utf-8").splitlines() if line.strip())

    def _count_artifacts(self) -> int:
        if not self.artifacts_dir.exists():
            return 0
        return sum(1 for path in self.artifacts_dir.rglob("*") if path.is_file())

    def _refresh_latest(self) -> None:
        latest_dir = self.run_dir.parent / "latest"
        if latest_dir.exists():
            shutil.rmtree(latest_dir)
        shutil.copytree(self.run_dir, latest_dir)

    def _resolve_path(self, name: str | Path) -> Path:
        path = Path(name)
        if not path.is_absolute():
            path = self.run_dir / path
        return path


def _read_hermes_export_records(output_path: Path, session_id: str, returncode: int, stderr: str) -> list[dict[str, Any]]:
    if returncode != 0:
        raise AssertionError(
            f"hermes sessions export failed for session_id={session_id}: returncode={returncode}, stderr={stderr.strip()}"
        )
    if not output_path.exists() or output_path.stat().st_size == 0:
        raise AssertionError(f"hermes sessions export produced no output for session_id={session_id}")

    records: list[dict[str, Any]] = []
    for line_no, line in enumerate(output_path.read_text(encoding="utf-8").splitlines(), start=1):
        if not line.strip():
            continue
        try:
            payload = json.loads(line)
        except json.JSONDecodeError as exc:
            raise AssertionError(f"invalid JSONL line {line_no} in hermes export for session_id={session_id}: {exc}") from exc
        if isinstance(payload, dict):
            records.append(payload)

    if not records:
        raise AssertionError(f"hermes sessions export was empty for session_id={session_id}")
    if not any(_document_matches_session_id(record, session_id) for record in records):
        raise AssertionError(f"hermes sessions export does not contain session_id={session_id}")
    return records


def _document_matches_session_id(document: dict[str, Any], session_id: str) -> bool:
    if document.get("id") == session_id:
        return True
    if document.get("session_id") == session_id:
        return True
    messages = document.get("messages")
    if isinstance(messages, list):
        for message in messages:
            if isinstance(message, dict) and (
                message.get("session_id") == session_id or message.get("id") == session_id
            ):
                return True
    return False


def _summarize_session_messages(records: list[dict[str, Any]]) -> dict[str, Any]:
    roles: set[str] = set()
    message_count = 0

    for record in records:
        messages = record.get("messages")
        if isinstance(messages, list):
            for message in messages:
                if not isinstance(message, dict):
                    continue
                message_count += 1
                role = _message_role(message)
                if role:
                    roles.add(role)
            continue

        role = _message_role(record)
        if role and ("content" in record or "text" in record):
            message_count += 1
            roles.add(role)

    return {
        "message_count": message_count,
        "message_roles": sorted(roles),
        "has_user_message": "user" in roles,
        "has_assistant_message": "assistant" in roles,
    }


def _message_role(message: dict[str, Any]) -> str | None:
    for key in ("role", "author", "type"):
        value = message.get(key)
        if isinstance(value, str) and value:
            return value
    return None
