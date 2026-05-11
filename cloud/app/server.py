from __future__ import annotations

import argparse
import asyncio
import json
import os
import sys
import tempfile
import threading
from email import policy
from email.parser import BytesParser
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from typing import Any
from urllib.parse import parse_qs, urlparse

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from .device_api import DeviceAudioApp, create_default_app
from .ws_media_gateway import WebSocketMediaGateway, serve_ws_media


def run(
    host: str = "127.0.0.1",
    port: int = 8000,
    app: DeviceAudioApp | None = None,
    *,
    ws_host: str = "127.0.0.1",
    ws_port: int = 8001,
    enable_ws: bool = True,
) -> None:
    ws_thread: threading.Thread | None = None
    if app is None and enable_ws:
        gateway = WebSocketMediaGateway()
        app = create_default_app(event_sink=gateway)
        gateway.session_manager = app.session_manager
        ws_thread = _start_ws_thread(gateway, ws_host, ws_port)
    else:
        app = app or create_default_app()

    class Handler(DeviceRequestHandler):
        device_app = app

    server = ThreadingHTTPServer((host, port), Handler)
    print(f"Pixel Soul Cloud app listening on http://{host}:{port}")
    if enable_ws:
        print(f"Pixel Soul Cloud WS device plane listening on ws://{ws_host}:{ws_port}/v1/ws/device")
    server.serve_forever()


class DeviceRequestHandler(BaseHTTPRequestHandler):
    device_app: DeviceAudioApp

    def do_GET(self) -> None:
        parsed = urlparse(self.path)
        legacy_enabled = _legacy_rest_enabled()
        if parsed.path == "/healthz" or (legacy_enabled and parsed.path == "/v1/health"):
            self._write_json(200, self.device_app.health())
            return
        if not legacy_enabled:
            self._write_json(404, {"ok": False, "error": {"code": "NOT_FOUND", "message": parsed.path}})
            return
        if parsed.path == "/v1/device/config":
            query = parse_qs(parsed.query)
            device_id = query.get("device_id", [None])[0]
            self._write_json(200, self.device_app.device_config(device_id))
            return
        if parsed.path == "/v1/session/status":
            query = parse_qs(parsed.query)
            device_id = query.get("device_id", [None])[0]
            response = self.device_app.session_status(device_id)
            self._write_json(200 if response.get("ok") else 400, response)
            return
        self._write_json(404, {"ok": False, "error": {"code": "NOT_FOUND", "message": parsed.path}})

    def do_POST(self) -> None:
        parsed = urlparse(self.path)
        if not _legacy_rest_enabled():
            self._write_json(404, {"ok": False, "error": {"code": "NOT_FOUND", "message": parsed.path}})
            return
        if parsed.path not in {"/v1/device/audio", "/v1/session/audio", "/v1/session/start", "/v1/session/event", "/v1/session/end"}:
            self._write_json(404, {"ok": False, "error": {"code": "NOT_FOUND", "message": parsed.path}})
            return

        try:
            content_type = self.headers.get("Content-Type", "")
            body = self.rfile.read(int(self.headers.get("Content-Length", "0")))
            if parsed.path == "/v1/device/audio":
                audio_ref, metadata = parse_device_audio_body(content_type, body)
                response = self.device_app.handle_device_audio(audio_ref=audio_ref, metadata=metadata)
            elif parsed.path == "/v1/session/audio":
                audio_ref, metadata = parse_device_audio_body(content_type, body)
                response = self.device_app.handle_session_audio(audio_ref=audio_ref, metadata=metadata)
            elif parsed.path == "/v1/session/start":
                response = self.device_app.start_session(parse_json_body(content_type, body))
            elif parsed.path == "/v1/session/event":
                response = self.device_app.handle_session_event(parse_json_body(content_type, body))
            else:
                response = self.device_app.end_session(parse_json_body(content_type, body))
            self._write_json(200 if response.get("ok") else 500, response)
        except ValueError as exc:
            self._write_json(400, {
                "ok": False,
                "status": "error",
                "error": {
                    "phase": "invalid_request",
                    "code": "INVALID_REQUEST",
                    "message": str(exc),
                    "retryable": False,
                },
                "data": None,
            })

    def log_message(self, format: str, *args: Any) -> None:
        return

    def _write_json(self, status: int, payload: dict[str, Any]) -> None:
        raw = json.dumps(payload, ensure_ascii=False).encode("utf-8")
        self.send_response(status)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(raw)))
        self.end_headers()
        self.wfile.write(raw)


def parse_device_audio_body(content_type: str, body: bytes) -> tuple[str, dict[str, Any]]:
    if "application/json" in content_type:
        payload = json.loads(body.decode("utf-8"))
        if not isinstance(payload, dict):
            raise ValueError("JSON body must be an object")
        audio_ref = payload.get("audio_ref")
        if not isinstance(audio_ref, str) or not audio_ref:
            raise ValueError("audio_ref is required")
        metadata = payload.get("metadata")
        if not isinstance(metadata, dict):
            metadata = {}
        for key in ("user_id", "device_id", "session_id", "request_id", "source", "task", "workspace", "model", "timeout_ms"):
            if key in payload and key not in metadata:
                metadata[key] = payload[key]
        return audio_ref, metadata

    if "multipart/form-data" in content_type:
        return _parse_multipart(content_type, body)

    raise ValueError(f"unsupported content type: {content_type or '<missing>'}")


def _legacy_rest_enabled() -> bool:
    return os.environ.get("CLOUD_ENABLE_LEGACY_REST") == "1"


def parse_json_body(content_type: str, body: bytes) -> dict[str, Any]:
    if "application/json" not in content_type:
        raise ValueError(f"unsupported content type: {content_type or '<missing>'}")
    if not body:
        return {}
    payload = json.loads(body.decode("utf-8"))
    if not isinstance(payload, dict):
        raise ValueError("JSON body must be an object")
    return payload


def _parse_multipart(content_type: str, body: bytes) -> tuple[str, dict[str, Any]]:
    raw = (
        f"Content-Type: {content_type}\r\n"
        "MIME-Version: 1.0\r\n\r\n"
    ).encode("utf-8") + body
    message = BytesParser(policy=policy.default).parsebytes(raw)
    metadata: dict[str, Any] = {}
    audio_ref = ""

    for part in message.iter_parts():
        name = part.get_param("name", header="content-disposition")
        if name == "metadata":
            text = part.get_content()
            parsed = json.loads(text)
            if not isinstance(parsed, dict):
                raise ValueError("metadata must be a JSON object")
            metadata = parsed
        elif name == "audio":
            filename = part.get_filename() or "input.wav"
            suffix = Path(filename).suffix or ".wav"
            data = part.get_payload(decode=True)
            if not data:
                raise ValueError("audio file is empty")
            handle = tempfile.NamedTemporaryFile(prefix="pixel_soul_", suffix=suffix, delete=False)
            with handle:
                handle.write(data)
            audio_ref = handle.name

    if not audio_ref:
        raise ValueError("audio field is required")
    return audio_ref, metadata


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--host", default="127.0.0.1")
    parser.add_argument("--port", type=int, default=8000)
    parser.add_argument("--ws-host", default="127.0.0.1")
    parser.add_argument("--ws-port", type=int, default=8001)
    parser.add_argument("--no-ws", action="store_true")
    args = parser.parse_args()
    run(args.host, args.port, ws_host=args.ws_host, ws_port=args.ws_port, enable_ws=not args.no_ws)


def _start_ws_thread(gateway: WebSocketMediaGateway, host: str, port: int) -> threading.Thread:
    def target() -> None:
        async def main_loop() -> None:
            server = await serve_ws_media(gateway, host, port)
            await asyncio.Future()
            server.close()
            await server.wait_closed()

        asyncio.run(main_loop())

    thread = threading.Thread(target=target, daemon=True)
    thread.start()
    return thread


if __name__ == "__main__":
    main()
