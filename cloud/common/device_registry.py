from __future__ import annotations

import json
import threading
import time
from pathlib import Path
from typing import Any
from uuid import uuid4


DEFAULT_REGISTRY_PATH = Path(__file__).resolve().parents[1] / "data" / "device_registry.jsonl"


class DeviceRegistry:
    def __init__(self, path: str | Path | None = None):
        self.path = Path(path) if path is not None else DEFAULT_REGISTRY_PATH
        self._lock = threading.Lock()

    def register_or_update(
        self,
        *,
        device_id: str | None = None,
        client_config: dict[str, Any] | None = None,
        negotiated_config: dict[str, Any] | None = None,
        event: str = "register",
    ) -> dict[str, Any]:
        client_config = client_config or {}
        identity = _identity_from_config(client_config)
        if device_id is None and identity:
            recovered = self.latest_by_identity(**identity)
            if recovered is not None:
                device_id = str(recovered.get("device_id") or "")

        record = {
            "ts_ms": int(time.time() * 1000),
            "event": event,
            "device_id": device_id or f"dev_{uuid4().hex[:12]}",
            "client_config": client_config,
            "negotiated_config": negotiated_config or {},
        }
        self.path.parent.mkdir(parents=True, exist_ok=True)
        with self._lock:
            with self.path.open("a", encoding="utf-8") as handle:
                handle.write(json.dumps(record, ensure_ascii=False) + "\n")
        return record

    def latest(self, device_id: str) -> dict[str, Any] | None:
        if not self.path.is_file():
            return None
        latest: dict[str, Any] | None = None
        with self._lock:
            for line in self.path.read_text(encoding="utf-8").splitlines():
                if not line.strip():
                    continue
                try:
                    record = json.loads(line)
                except json.JSONDecodeError:
                    continue
                if isinstance(record, dict) and record.get("device_id") == device_id:
                    latest = record
        return latest

    def exists(self, device_id: str) -> bool:
        return self.latest(device_id) is not None

    def latest_by_identity(self, *, chip_id: str | None = None, mac_hash: str | None = None) -> dict[str, Any] | None:
        if not self.path.is_file():
            return None
        latest: dict[str, Any] | None = None
        with self._lock:
            for line in self.path.read_text(encoding="utf-8").splitlines():
                if not line.strip():
                    continue
                try:
                    record = json.loads(line)
                except json.JSONDecodeError:
                    continue
                config = record.get("client_config") if isinstance(record, dict) else None
                config = config if isinstance(config, dict) else {}
                data = config.get("data") if isinstance(config.get("data"), dict) else {}
                record_chip = config.get("chip_id") or data.get("chip_id")
                record_mac = config.get("mac_hash") or data.get("mac_hash")
                chip_matches = chip_id and record_chip == chip_id
                mac_matches = mac_hash and record_mac == mac_hash
                if chip_matches or mac_matches:
                    latest = record
        return latest

    def export_snapshot(self, target_path: str | Path) -> Path | None:
        if not self.path.is_file():
            return None
        target = Path(target_path)
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_text(self.path.read_text(encoding="utf-8"), encoding="utf-8")
        return target


def _identity_from_config(config: dict[str, Any]) -> dict[str, str | None]:
    data = config.get("data") if isinstance(config.get("data"), dict) else {}
    return {
        "chip_id": config.get("chip_id") or data.get("chip_id"),
        "mac_hash": config.get("mac_hash") or data.get("mac_hash"),
    }
