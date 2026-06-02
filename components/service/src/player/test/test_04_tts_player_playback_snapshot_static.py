#!/usr/bin/env python3
"""T04: TTSPlayer exposes local PCM backlog and playback activity."""

from __future__ import annotations

import pathlib
import sys


CASE_ID = "TTS_PLAYER_T04_PLAYBACK_SNAPSHOT_STATIC"
REPO_ROOT = pathlib.Path(__file__).resolve().parents[5]
TTS_HEADER = REPO_ROOT / "components" / "service" / "include" / "tts_player.h"
TTS_SOURCE = REPO_ROOT / "components" / "service" / "src" / "player" / "tts_player.c"


def require(condition: bool, reason: str) -> None:
    if not condition:
        raise AssertionError(reason)


def main() -> int:
    result = "FAIL"
    reason = ""
    try:
        header = TTS_HEADER.read_text(encoding="utf-8")
        source = TTS_SOURCE.read_text(encoding="utf-8")

        for token in (
            "tts_player_snapshot_t",
            "bool running;",
            "bool playback_active;",
            "uint32_t queued_bytes;",
            "uint32_t backlog_ms;",
            "void tts_player_get_snapshot(tts_player_t *player, tts_player_snapshot_t *out);",
        ):
            require(token in header, f"missing player snapshot API token: {token}")

        require("#define TTS_PLAYER_PCM_BYTES_PER_MS 32U" in source,
                "player backlog conversion must use 32 PCM bytes/ms")
        require("#define TTS_PLAYER_DRAIN_GRACE_MS     120U" in source,
                "player must keep a short drain grace after its last PCM write")
        require("player->last_pcm_write_ms = tts_player_now_ms();" in source,
                "successful PCM writes must update the recent playback timestamp")
        require("rb_bytes_filled(player->config.audio_rx_ringbuf)" in source,
                "player snapshot must read the queued PCM bytes")
        require("snapshot.queued_bytes / TTS_PLAYER_PCM_BYTES_PER_MS" in source,
                "player snapshot must estimate backlog from PCM bytes")
        require("now_ms - player->last_pcm_write_ms <= TTS_PLAYER_DRAIN_GRACE_MS" in source,
                "player snapshot must account for PCM already handed to AudioService")

        result = "PASS"
        return 0
    except Exception as exc:
        reason = f"{type(exc).__name__}: {exc}"
        return 1
    finally:
        print(f"CASE: {CASE_ID}")
        print(f"RESULT: {result}")
        print(f"REASON: {reason}")


if __name__ == "__main__":
    sys.exit(main())
