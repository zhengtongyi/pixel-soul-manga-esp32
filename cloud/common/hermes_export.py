from __future__ import annotations

import json
import shutil
from dataclasses import dataclass
from pathlib import Path
from typing import Any


CLOUD_ROOT = Path(__file__).resolve().parents[1]
DEFAULT_EXPORT_DIRS = (
    CLOUD_ROOT / "tests" / "app_test",
    CLOUD_ROOT / "tests" / "session_test",
    CLOUD_ROOT / "common" / "logs",
)


@dataclass(frozen=True)
class HermesExportImportResult:
    status: str
    hermes_session_id: str | None
    source_path: str | None
    output_path: str | None
    message: str


class HermesSessionExporter:
    def __init__(self, search_dirs: list[str | Path] | tuple[str | Path, ...] | None = None):
        self.search_dirs = tuple(Path(item) for item in (search_dirs or DEFAULT_EXPORT_DIRS))

    def import_export(
        self,
        *,
        hermes_session_id: str | None,
        output_path: str | Path,
    ) -> HermesExportImportResult:
        output = Path(output_path)
        if not hermes_session_id:
            return HermesExportImportResult("skipped", None, None, None, "missing hermes_session_id")

        source = self.find_export(hermes_session_id)
        if source is None:
            return HermesExportImportResult(
                "missing",
                hermes_session_id,
                None,
                None,
                "Hermes JSONL export was not found in configured search dirs.",
            )

        output.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(source, output)
        return HermesExportImportResult(
            "imported",
            hermes_session_id,
            str(source),
            str(output),
            "Hermes JSONL export imported.",
        )

    def find_export(self, hermes_session_id: str) -> Path | None:
        for directory in self.search_dirs:
            if not directory.is_dir():
                continue
            direct_matches = [
                directory / f"hermes_session_{hermes_session_id}.jsonl",
                directory / f"{hermes_session_id}.jsonl",
            ]
            for candidate in direct_matches:
                if _is_matching_export(candidate, hermes_session_id):
                    return candidate

            for candidate in directory.rglob("*.jsonl"):
                if _is_matching_export(candidate, hermes_session_id):
                    return candidate
        return None


def _is_matching_export(path: Path, hermes_session_id: str) -> bool:
    if not path.is_file():
        return False
    try:
        first_line = path.read_text(encoding="utf-8").splitlines()[0]
    except (OSError, IndexError, UnicodeDecodeError):
        return False
    try:
        first_record = json.loads(first_line)
    except json.JSONDecodeError:
        return False
    if not isinstance(first_record, dict):
        return False
    if first_record.get("type") == "hermes_session_ref":
        return False
    return _record_contains_session_id(first_record, hermes_session_id)


def _record_contains_session_id(record: dict[str, Any], hermes_session_id: str) -> bool:
    for key in ("id", "session_id", "hermes_session_id"):
        if record.get(key) == hermes_session_id:
            return True
    return False
