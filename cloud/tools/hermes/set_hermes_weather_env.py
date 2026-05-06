#!/usr/bin/env python3
from __future__ import annotations

import argparse
import sys
from pathlib import Path


ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "cloud"))

from clients.agent_client.benchmark import restart_profile


PROFILE_PORTS = {
    "qwen35-bailian": 8643,
    "gemini25-cliproxy": 8644,
    "deepseek-v4-flash": 8645,
    "modelscope-qwen-coder": 8646,
}


def main() -> int:
    parser = argparse.ArgumentParser(description="Restart Hermes profiles with weather runtime env.")
    parser.add_argument("--profile", action="append", choices=sorted(PROFILE_PORTS), required=True)
    parser.add_argument("--provider", default="mock")
    parser.add_argument("--scenario", default="error")
    parser.add_argument("--hermes-bin", default="/root/.local/bin/hermes")
    parser.add_argument("--profiles-dir", default="/root/.hermes/profiles")
    args = parser.parse_args()

    env = {
        "WEATHER_PROVIDER": args.provider,
        "WEATHER_MOCK_SCENARIO": args.scenario,
    }
    for profile in args.profile:
        result = restart_profile(
            profile=profile,
            port=PROFILE_PORTS[profile],
            hermes_bin=Path(args.hermes_bin),
            profiles_dir=Path(args.profiles_dir),
            extra_env=env,
        )
        print(
            f"{profile}: old_pid={result.get('old_pid')} "
            f"new_pid={result.get('new_pid')} restart_ms={result.get('restart_ms'):.0f}"
        )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
