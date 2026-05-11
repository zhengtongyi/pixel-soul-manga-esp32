from __future__ import annotations

import argparse
import json
from typing import Any
from urllib.request import Request, urlopen


def post_device_audio(
    base_url: str,
    *,
    audio_ref: str,
    metadata: dict[str, Any] | None = None,
    timeout: float = 30,
) -> dict[str, Any]:
    payload = json.dumps({
        "audio_ref": audio_ref,
        "metadata": metadata or {"source": "test"},
    }).encode("utf-8")
    request = Request(
        base_url.rstrip("/") + "/v1/device/audio",
        data=payload,
        headers={"Content-Type": "application/json"},
        method="POST",
    )
    with urlopen(request, timeout=timeout) as response:
        return json.loads(response.read().decode("utf-8"))


def post_session_start(base_url: str, *, device_id: str, timeout: float = 30) -> dict[str, Any]:
    return _post_json(base_url.rstrip("/") + "/v1/session/start", {"device_id": device_id}, timeout=timeout)


def post_session_audio(
    base_url: str,
    *,
    device_id: str,
    session_id: str,
    audio_ref: str,
    metadata: dict[str, Any] | None = None,
    timeout: float = 30,
) -> dict[str, Any]:
    payload = {
        "audio_ref": audio_ref,
        "device_id": device_id,
        "session_id": session_id,
        "metadata": metadata or {"source": "test"},
    }
    return _post_json(base_url.rstrip("/") + "/v1/session/audio", payload, timeout=timeout)


def post_session_event(
    base_url: str,
    *,
    device_id: str,
    session_id: str,
    event_type: str,
    turn_id: str | None = None,
    timeout: float = 30,
) -> dict[str, Any]:
    payload = {
        "device_id": device_id,
        "session_id": session_id,
        "turn_id": turn_id,
        "event_type": event_type,
    }
    return _post_json(base_url.rstrip("/") + "/v1/session/event", payload, timeout=timeout)


def _post_json(url: str, payload: dict[str, Any], *, timeout: float) -> dict[str, Any]:
    request = Request(
        url,
        data=json.dumps(payload).encode("utf-8"),
        headers={"Content-Type": "application/json"},
        method="POST",
    )
    with urlopen(request, timeout=timeout) as response:
        return json.loads(response.read().decode("utf-8"))


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--base-url", default="http://127.0.0.1:8000")
    parser.add_argument("--audio-ref", default="file:///tmp/pixel-soul-mock.wav")
    parser.add_argument("--device-id", default="pixel-soul-001")
    parser.add_argument("--session-id", default="sess-mock")
    parser.add_argument("--request-id", default="req-mock")
    args = parser.parse_args()

    response = post_device_audio(
        args.base_url,
        audio_ref=args.audio_ref,
        metadata={
            "source": "test",
            "device_id": args.device_id,
            "session_id": args.session_id,
            "request_id": args.request_id,
        },
    )
    print(json.dumps(response, ensure_ascii=False, indent=2))


if __name__ == "__main__":
    main()
