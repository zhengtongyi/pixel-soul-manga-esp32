from __future__ import annotations

import argparse
import json
import os
import sys
import threading
from pathlib import Path
from http.server import ThreadingHTTPServer

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from .device_api import create_default_app
from .mock_client import post_device_audio, post_session_audio, post_session_start
from .server import DeviceRequestHandler
from session.events import RecordingEventSink


def run_mock_e2e(
    *,
    output_dir: str | Path | None = None,
    audio_ref: str = "file:///tmp/pixel-soul-mock.wav",
    case: str = "legacy",
) -> dict:
    cloud_root = Path(__file__).resolve().parents[1]
    output_dir = Path(output_dir) if output_dir is not None else cloud_root / "tests" / "app_test"
    config_path = output_dir / "_mock_resources.json"
    output_dir.mkdir(parents=True, exist_ok=True)
    config_path.write_text(json.dumps(_mock_resources_config(), ensure_ascii=False, indent=2), encoding="utf-8")

    event_sink = RecordingEventSink()
    app = create_default_app(
        config_path=config_path,
        workspace=str(cloud_root.parent),
        trace_archive_dir=output_dir,
        event_sink=event_sink,
    )

    class Handler(DeviceRequestHandler):
        device_app = app

    old_env = os.environ.get("CLOUD_ENABLE_LEGACY_REST")
    os.environ["CLOUD_ENABLE_LEGACY_REST"] = "1"
    server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    thread = threading.Thread(target=server.serve_forever, daemon=True)
    thread.start()
    try:
        port = server.server_address[1]
        base_url = f"http://127.0.0.1:{port}"
        if case == "session":
            started = post_session_start(base_url, device_id="mock-device", timeout=10)
            session_id = started["data"]["session_id"]
            response = post_session_audio(
                base_url,
                audio_ref=audio_ref,
                device_id="mock-device",
                session_id=session_id,
                metadata={"source": "test", "request_id": "mock-request"},
                timeout=10,
            )
            if isinstance(response.get("data"), dict):
                response["data"]["mock_ws_media_events"] = [event.to_dict() for event in event_sink.events]
            return response
        return post_device_audio(
            base_url,
            audio_ref=audio_ref,
            metadata={
                "source": "test",
                "device_id": "mock-device",
                "session_id": "mock-session",
                "request_id": "mock-request",
            },
            timeout=10,
        )
    finally:
        server.shutdown()
        server.server_close()
        thread.join(timeout=2)
        if old_env is None:
            os.environ.pop("CLOUD_ENABLE_LEGACY_REST", None)
        else:
            os.environ["CLOUD_ENABLE_LEGACY_REST"] = old_env


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--output-dir", default=None)
    parser.add_argument("--audio-ref", default="file:///tmp/pixel-soul-mock.wav")
    parser.add_argument("--case", choices=["legacy", "session"], default="legacy")
    args = parser.parse_args()
    response = run_mock_e2e(output_dir=args.output_dir, audio_ref=args.audio_ref, case=args.case)
    print(json.dumps(response, ensure_ascii=False, indent=2))


def _mock_resources_config():
    return {
        "resources": {
            "asr": {
                "default": "mock-asr",
                "items": {
                    "mock-asr": {
                        "url": "mock://asr/transcribe",
                        "timeout_ms": 5000,
                        "protocol": "http",
                        "api_format": "mock",
                    }
                },
            },
            "agent": {
                "default": "mock-agent",
                "items": {
                    "mock-agent": {
                        "url": "mock://agent/run",
                        "timeout_ms": 5000,
                        "backend": "mock",
                        "protocol": "http",
                    }
                },
            },
            "tts": {
                "default": "mock-tts",
                "items": {
                    "mock-tts": {
                        "url": "mock://tts/synthesize",
                        "timeout_ms": 5000,
                        "backend": "mock",
                        "protocol": "http",
                        "api_format": "mock",
                        "default_format": "mp3",
                    }
                },
            },
        }
    }


if __name__ == "__main__":
    main()
