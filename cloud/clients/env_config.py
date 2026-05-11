from __future__ import annotations

import os
from pathlib import Path


def config_env_path(name: str) -> Path:
    return Path(__file__).resolve().parents[1] / "configs" / name


def resolve_env_value(name: str | None, fallback_env_path: str | Path) -> str | None:
    if not name:
        return None

    value = os.environ.get(name)
    if value:
        return value

    return _read_env_file(Path(fallback_env_path)).get(name)


def _read_env_file(path: Path) -> dict[str, str]:
    try:
        lines = path.read_text(encoding="utf-8").splitlines()
    except FileNotFoundError:
        return {}

    values: dict[str, str] = {}
    for raw_line in lines:
        line = raw_line.strip()
        if not line or line.startswith("#") or "=" not in line:
            continue
        if line.startswith("export "):
            line = line.removeprefix("export ").strip()
        key, value = line.split("=", 1)
        key = key.strip()
        value = value.strip().strip('"').strip("'")
        if key and value:
            values[key] = value
    return values
