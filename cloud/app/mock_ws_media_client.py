from __future__ import annotations

import argparse
import asyncio
import json
from typing import Any


async def collect_ws_media_events(
    url: str,
    *,
    max_events: int = 10,
    timeout: float = 10.0,
) -> list[dict[str, Any]]:
    try:
        import websockets
    except ModuleNotFoundError as exc:
        raise RuntimeError("websockets package is required for mock WS media client") from exc

    events: list[dict[str, Any]] = []
    async with websockets.connect(url) as websocket:
        await websocket.send(json.dumps({
            "type": "device_hello",
            "device_id": "mock-device",
            "config": {
                "audio_format": {
                    "format": "pcm_s16le",
                    "sample_rate": 16000,
                    "channels": 1,
                },
            },
        }, ensure_ascii=False))
        while len(events) < max_events:
            try:
                message = await asyncio.wait_for(websocket.recv(), timeout=timeout)
            except asyncio.TimeoutError:
                break
            if isinstance(message, bytes):
                events.append({"type": "binary_pcm", "bytes": len(message)})
                continue
            parsed = json.loads(message)
            if isinstance(parsed, dict):
                events.append(parsed)
    return events


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--url", default="ws://127.0.0.1:8001/v1/ws/device")
    parser.add_argument("--max-events", type=int, default=10)
    parser.add_argument("--timeout", type=float, default=10.0)
    args = parser.parse_args()
    events = asyncio.run(collect_ws_media_events(args.url, max_events=args.max_events, timeout=args.timeout))
    print(json.dumps(events, ensure_ascii=False, indent=2))


if __name__ == "__main__":
    main()
