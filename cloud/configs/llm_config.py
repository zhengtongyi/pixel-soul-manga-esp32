from __future__ import annotations

import json
import subprocess
from pathlib import Path
from typing import Any


class LlmConfig:
    def __init__(self, config_path: str | Path):
        raw = json.loads(Path(config_path).read_text(encoding="utf-8"))
        self.provider = raw.get("provider") or ""
        self.default_model = raw.get("default_model") or ""
        hermes_section = raw.get("hermes")
        self.hermes_sync_on_init = (
            isinstance(hermes_section, dict) and hermes_section.get("sync_on_init", False)
        )

    def ensure_hermes_model(self, hermes_bin: str = "hermes") -> bool:
        if not self.default_model or not self.hermes_sync_on_init:
            return False
        try:
            result = subprocess.run(
                [hermes_bin, "config", "set", f"model.default", self.default_model],
                capture_output=True, text=True, timeout=10,
            )
            return result.returncode == 0
        except (FileNotFoundError, subprocess.TimeoutExpired, OSError):
            return False


_llm_config: LlmConfig | None = None


def get_llm_config(config_path: str | Path | None = None) -> LlmConfig:
    global _llm_config
    if _llm_config is not None:
        return _llm_config
    if config_path is None:
        config_path = Path(__file__).resolve().parent / "llm.json"
    _llm_config = LlmConfig(config_path)
    return _llm_config
