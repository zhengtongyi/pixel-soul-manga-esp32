from __future__ import annotations

import json
import platform
import shutil
import sys
import time
from datetime import datetime, timezone
from pathlib import Path
from typing import Any


RECORD_ROOT = Path("cloud_new/tests/record/v0.6/asr_client")


def now_ms() -> int:
    return time.time_ns() // 1_000_000


def make_run_id() -> str:
    return datetime.now().strftime("run_%Y%m%d_%H%M%S")


class AsrTestRecorder:
    def __init__(self, run_dir: Path | None = None) -> None:
        self.run_dir = run_dir or RECORD_ROOT / "runs" / make_run_id()
        self.artifacts_dir = self.run_dir / "artifacts"
        self.started_at_ms = now_ms()
        self._local_test_calls: list[dict[str, Any]] = []
        self._real_calls: list[dict[str, Any]] = []
        self._timing_cases: list[dict[str, Any]] = []
        self.run_dir.mkdir(parents=True, exist_ok=True)
        self.artifacts_dir.mkdir(parents=True, exist_ok=True)
        self.event("suite", "suite_started")
        self._write_raw("INFO", f"asr_client test run started run_id={self.run_dir.name}")

    def event(self, case_id: str, event: str, **data: Any) -> None:
        payload = {"ts_ms": now_ms(), "case_id": case_id, "event": event, **data}
        with (self.run_dir / "events.jsonl").open("a", encoding="utf-8") as file_obj:
            file_obj.write(json.dumps(payload, ensure_ascii=False) + "\n")

    def write_case(self, case_id: str, payload: dict[str, Any]) -> None:
        self._write_json(self.run_dir / f"{case_id}.json", payload)
        self._write_raw("INFO", f"case_finished {case_id} result={payload.get('result')}")

    def record_real_call(self, payload: dict[str, Any]) -> None:
        self._real_calls.append(payload)

    def record_local_test_call(self, payload: dict[str, Any]) -> None:
        self._local_test_calls.append(payload)

    def record_timing(self, payload: dict[str, Any]) -> None:
        self._timing_cases.append(payload)

    def write_artifact_bytes(self, name: str, content: bytes) -> str:
        path = self.artifacts_dir / name
        path.write_bytes(content)
        return str(path.relative_to(self.run_dir)).replace("\\", "/")

    def finalize(
        self,
        *,
        total: int,
        passed: int,
        failed: int,
        skipped: int,
        real_provider_enabled: bool,
        providers_tested: list[str] | None = None,
    ) -> None:
        ended_at_ms = now_ms()
        summary = {
            "run_id": self.run_dir.name,
            "suite": "clients/asr_client",
            "started_at_ms": self.started_at_ms,
            "ended_at_ms": ended_at_ms,
            "duration_ms": ended_at_ms - self.started_at_ms,
            "python_version": sys.version.split()[0],
            "platform": platform.platform(),
            "total": total,
            "passed": passed,
            "failed": failed,
            "skipped": skipped,
            "real_provider_enabled": real_provider_enabled,
            "providers_tested": providers_tested or self._providers_tested(real_provider_enabled),
            "result": "passed" if failed == 0 else "failed",
        }
        self._write_json(self.run_dir / "summary.json", summary)
        self._write_json(self.run_dir / "local_test_calls.json", {"calls": self._local_test_calls})
        self._write_json(self.run_dir / "real_calls.json", {"enabled": real_provider_enabled, "calls": self._real_calls})
        self._write_json(self.run_dir / "timing.json", self._timing_payload())
        self.event("suite", "suite_finished", result=summary["result"])
        self._write_raw("INFO", f"asr_client test run finished result={summary['result']}")
        self._refresh_latest()

    def _timing_payload(self) -> dict[str, Any]:
        latencies = [case.get("latency_ms") for case in self._timing_cases if case.get("latency_ms") is not None]
        queue_waits = [case.get("queue_wait_ms") for case in self._timing_cases if case.get("queue_wait_ms") is not None]
        model_loads = [case.get("model_load_ms") for case in self._timing_cases if case.get("model_load_ms") is not None]
        audio_prepares = [
            case.get("audio_prepare_ms") for case in self._timing_cases if case.get("audio_prepare_ms") is not None
        ]
        infer_latencies = [
            case.get("infer_latency_ms") for case in self._timing_cases if case.get("infer_latency_ms") is not None
        ]
        return {
            "suite": "clients/asr_client",
            "cases": self._timing_cases,
            "summary": {
                "max_latency_ms": max(latencies) if latencies else None,
                "avg_latency_ms": sum(latencies) / len(latencies) if latencies else None,
                "max_queue_wait_ms": max(queue_waits) if queue_waits else None,
                "max_model_load_ms": max(model_loads) if model_loads else None,
                "max_audio_prepare_ms": max(audio_prepares) if audio_prepares else None,
                "max_infer_latency_ms": max(infer_latencies) if infer_latencies else None,
            },
        }

    def _providers_tested(self, real_provider_enabled: bool) -> list[str]:
        providers: set[str] = set()
        if real_provider_enabled:
            providers.add("qwen3_local")
        return sorted(providers)

    def _refresh_latest(self) -> None:
        latest_dir = RECORD_ROOT / "latest"
        if latest_dir.exists():
            shutil.rmtree(latest_dir)
        shutil.copytree(self.run_dir, latest_dir)

    def _write_json(self, path: Path, payload: dict[str, Any]) -> None:
        path.write_text(json.dumps(payload, ensure_ascii=False, indent=2), encoding="utf-8")

    def _write_raw(self, level: str, message: str) -> None:
        stamp = datetime.now(timezone.utc).astimezone().isoformat(timespec="milliseconds")
        with (self.run_dir / "raw.log").open("a", encoding="utf-8") as file_obj:
            file_obj.write(f"[{stamp}] [{level}] {message}\n")
