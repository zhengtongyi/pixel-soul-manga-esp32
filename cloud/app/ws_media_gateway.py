from __future__ import annotations

import asyncio
import json
import concurrent.futures
import tempfile
import time
from pathlib import Path
from typing import Any
from urllib.parse import parse_qs, urlparse

try:
    from common import DeviceRegistry
except ModuleNotFoundError:
    from cloud.common import DeviceRegistry

from session.events import SessionEvent
from session.types import DeviceEventType, SessionAudioRequest, SessionEventRequest, SessionStartRequest, SessionStatusRequest


class WebSocketMediaGateway:
    def __init__(self, session_manager: Any | None = None, *, device_registry: DeviceRegistry | None = None):
        self.session_manager = session_manager
        self.device_registry = device_registry or DeviceRegistry()
        self._connections: dict[str, set[Any]] = {}
        self._pending_uploads: dict[str, dict[str, Any]] = {}
        self.audio_upload_timeout_seconds = 1.0
        self.max_audio_upload_bytes = 512 * 1024
        self._lock = asyncio.Lock()
        self._loop: asyncio.AbstractEventLoop | None = None

    async def register(self, device_id: str, connection: Any) -> None:
        self._loop = asyncio.get_running_loop()
        async with self._lock:
            self._connections.setdefault(device_id, set()).add(connection)

    async def unregister(self, device_id: str, connection: Any | None = None) -> None:
        async with self._lock:
            if device_id not in self._connections:
                return
            if connection is None:
                self._connections.pop(device_id, None)
                return
            self._connections[device_id].discard(connection)
            if not self._connections[device_id]:
                self._connections.pop(device_id, None)

    def is_connected(self, device_id: str) -> bool:
        return bool(self._connections.get(device_id))

    def send_event(self, device_id: str, event: SessionEvent) -> None:
        try:
            loop = asyncio.get_running_loop()
        except RuntimeError:
            loop = self._loop
            if loop is None or loop.is_closed():
                return
            future = asyncio.run_coroutine_threadsafe(self.send_event_async(device_id, event), loop)
            future.add_done_callback(_ignore_future_error)
            return
        loop.create_task(self.send_event_async(device_id, event))

    async def send_event_async(self, device_id: str, event: SessionEvent) -> None:
        payload = json.dumps(event.to_dict(), ensure_ascii=False)
        connections = list(self._connections.get(device_id) or [])
        for connection in connections:
            try:
                await connection.send(payload)
            except Exception:
                await self.unregister(device_id, connection)

    def send_binary(self, device_id: str, payload: bytes) -> None:
        try:
            loop = asyncio.get_running_loop()
        except RuntimeError:
            loop = self._loop
            if loop is None or loop.is_closed():
                return
            future = asyncio.run_coroutine_threadsafe(self.send_binary_async(device_id, payload), loop)
            future.add_done_callback(_ignore_future_error)
            return
        loop.create_task(self.send_binary_async(device_id, payload))

    async def send_binary_async(self, device_id: str, payload: bytes) -> None:
        connections = list(self._connections.get(device_id) or [])
        for connection in connections:
            try:
                await connection.send(payload)
            except Exception:
                await self.unregister(device_id, connection)

    async def handle_message(self, device_id: str, message: dict[str, Any] | bytes | str, connection: Any | None = None) -> str:
        if isinstance(message, bytes):
            if await self._handle_audio_binary(device_id, message):
                return device_id
            try:
                message = message.decode("utf-8")
            except UnicodeDecodeError:
                return device_id
        if isinstance(message, str):
            try:
                parsed = json.loads(message)
            except json.JSONDecodeError:
                return device_id
        else:
            parsed = message
        if not isinstance(parsed, dict):
            return device_id
        event_type = parsed.get("event_type") or parsed.get("type")
        if event_type == "ping":
            return device_id
        if event_type == "ack":
            return device_id
        if event_type in {"device_init", "device_hello"}:
            next_device_id = await self._handle_device_hello(device_id, parsed, connection)
            return next_device_id
        if event_type == "session_start" and self.session_manager is not None:
            await self._handle_session_start(device_id, parsed)
            return device_id
        if event_type == "audio_upload_begin" and self.session_manager is not None:
            await self._handle_audio_upload_begin(device_id, parsed)
            return device_id
        if event_type == "audio_upload_end" and self.session_manager is not None:
            await self._handle_audio_upload_end(device_id, parsed)
            return device_id
        if event_type == "config_ack":
            self.device_registry.register_or_update(
                device_id=device_id,
                client_config=parsed.get("config") if isinstance(parsed.get("config"), dict) else {},
                event="config_ack",
            )
            return device_id
        if event_type == "config_update":
            requested = parsed.get("config") if isinstance(parsed.get("config"), dict) else {}
            self.device_registry.register_or_update(device_id=device_id, client_config=requested, event="config_update")
            await self._send_config_offer(device_id)
            return device_id
        if event_type in {
            DeviceEventType.PLAYBACK_DONE,
            DeviceEventType.LOCAL_STOP,
            DeviceEventType.REPEATED_WAKE,
            DeviceEventType.VOLUME_DOWN,
            DeviceEventType.NEGATIVE_FEEDBACK,
        } and self.session_manager is not None:
            self.session_manager.handle_event(SessionEventRequest(
                device_id=device_id,
                session_id=parsed.get("session_id"),
                turn_id=parsed.get("turn_id"),
                event_type=event_type,
                client_time_ms=parsed.get("client_time_ms") if isinstance(parsed.get("client_time_ms"), int) else None,
                metadata=parsed.get("metadata") if isinstance(parsed.get("metadata"), dict) else None,
            ))
        return device_id

    async def _handle_device_hello(self, current_device_id: str, parsed: dict[str, Any], connection: Any | None) -> str:
        client_device_id = parsed.get("device_id") if isinstance(parsed.get("device_id"), str) else None
        client_config = parsed.get("config") if isinstance(parsed.get("config"), dict) else {}
        if isinstance(parsed.get("data"), dict):
            client_config = {**client_config, "data": parsed["data"]}
        event_type = str(parsed.get("type") or "device_hello")
        if event_type == "device_hello" and client_device_id and not self.device_registry.exists(client_device_id):
            await self._send_error(current_device_id, "device_not_registered", "device_id is not registered")
            return current_device_id
        record = self.device_registry.register_or_update(
            device_id=client_device_id,
            client_config=client_config,
            negotiated_config=_default_device_config(),
            event=event_type,
        )
        device_id = str(record["device_id"])
        if connection is not None and current_device_id != device_id:
            await self.unregister(current_device_id, connection)
            await self._replace_connection(device_id, connection)
            await self.register(device_id, connection)
        elif connection is not None and client_device_id:
            await self._replace_connection(device_id, connection)
            await self.register(device_id, connection)
        if event_type == "device_hello" and client_device_id:
            await self._send_json_event(device_id, "device_ready", {"device_id": device_id})
        else:
            await self._send_json_event(device_id, "device_registered", {"device_id": device_id})
        await self._send_config_result(device_id)
        await self._send_json_event(device_id, "session_state", {"cloud_state": "idle", "state": "idle"})
        await self._send_config_offer(device_id)
        if self.session_manager is not None:
            self.session_manager.handle_event(SessionEventRequest(
                device_id=device_id,
                session_id=None,
                turn_id=None,
                event_type=DeviceEventType.WS_CONNECTED,
            ))
        return device_id

    async def _replace_connection(self, device_id: str, connection: Any) -> None:
        old_connections = [conn for conn in self._connections.get(device_id, set()) if conn is not connection]
        for old in old_connections:
            close = getattr(old, "close", None)
            if close is not None:
                result = close()
                if asyncio.iscoroutine(result):
                    await result
        self._connections[device_id] = {connection}

    async def _handle_session_start(self, device_id: str, parsed: dict[str, Any]) -> None:
        response = self.session_manager.start_session(SessionStartRequest(
            device_id=device_id,
            request_id=parsed.get("request_id") if isinstance(parsed.get("request_id"), str) else None,
            metadata=parsed.get("data") if isinstance(parsed.get("data"), dict) else None,
        ))
        data = response.get("data") if isinstance(response.get("data"), dict) else {}
        if data:
            await self._send_json_event(device_id, "session_started", data)
        cold_start = isinstance(parsed.get("data"), dict) and bool(parsed["data"].get("cold_start_warmup"))
        if cold_start:
            await self._run_cold_start_warmup(device_id, str(data.get("session_id") or ""))

    async def _run_cold_start_warmup(self, device_id: str, session_id: str) -> None:
        await self._send_json_event(device_id, "session_state", {"cloud_state": "thinking", "state": "thinking"}, session_id=session_id)
        result = await asyncio.to_thread(self.session_manager.warmup_device, device_id, force=True, session_id=session_id)
        await self._send_json_event(device_id, "session_state", {"cloud_state": "synthesizing", "state": "synthesizing"}, session_id=session_id)
        text = "我在"
        if isinstance(result, dict) and result.get("text"):
            text = str(result["text"])
        pcm_path = Path(str(result.get("pcm_path") or "")) if isinstance(result, dict) else Path()
        pcm_payload = pcm_path.read_bytes() if pcm_path.is_file() else b""
        warmup_data = {k: v for k, v in result.items() if k != "pcm_bytes"} if isinstance(result, dict) else {}
        await self._send_json_event(device_id, "wake_greeting", {"text": text, "warmup": warmup_data}, session_id=session_id)
        await self._send_json_event(device_id, "tts_chunk_begin", {
            "kind": "wake_greeting",
            "seq": 1,
            "text": text,
            "audio_format": "pcm_s16le",
            "sample_rate": 16000,
            "channels": 1,
            "bits_per_sample": 16,
            "endian": "little",
            "bytes": len(pcm_payload),
        }, session_id=session_id)
        if pcm_payload:
            await self.send_binary_async(device_id, pcm_payload)
        await self._send_json_event(device_id, "tts_chunk_end", {"kind": "wake_greeting", "seq": 1, "bytes": len(pcm_payload)}, session_id=session_id)
        await self._send_json_event(device_id, "tts_done", {"kind": "wake_greeting", "chunk_count": 1}, session_id=session_id)
        await self._send_json_event(device_id, "session_state", {"cloud_state": "idle", "state": "idle"}, session_id=session_id)

    async def _handle_audio_upload_begin(self, device_id: str, parsed: dict[str, Any]) -> None:
        self._cleanup_upload_timeouts()
        session_id = parsed.get("session_id") if isinstance(parsed.get("session_id"), str) else None
        status = self.session_manager.get_status(SessionStatusRequest(device_id=device_id))
        active_session_id = ((status.get("data") or {}).get("session_id") if isinstance(status.get("data"), dict) else None)
        if not session_id or session_id != active_session_id:
            await self._send_error(device_id, "session_expired", "session_id is not active")
            return
        data = parsed.get("data") if isinstance(parsed.get("data"), dict) else {}
        expected_bytes = int(data.get("bytes") or 0)
        if expected_bytes > self.max_audio_upload_bytes:
            await self._send_error(device_id, "audio_too_large", "audio upload is too large", session_id=session_id)
            return
        self._pending_uploads[device_id] = {
            "request_id": parsed.get("request_id"),
            "session_id": session_id,
            "started_at": time.monotonic(),
            "bytes": bytearray(),
            "data": data,
        }

    async def _handle_audio_binary(self, device_id: str, payload: bytes) -> bool:
        pending = self._pending_uploads.get(device_id)
        if pending is None:
            return False
        pending["bytes"].extend(payload)
        if len(pending["bytes"]) > self.max_audio_upload_bytes:
            self._pending_uploads.pop(device_id, None)
            await self._send_error(device_id, "audio_too_large", "audio upload is too large", session_id=pending.get("session_id"))
        return True

    async def _handle_audio_upload_end(self, device_id: str, parsed: dict[str, Any]) -> None:
        pending = self._pending_uploads.pop(device_id, None)
        session_id = parsed.get("session_id") if isinstance(parsed.get("session_id"), str) else None
        if pending is None or not pending.get("bytes"):
            await self._send_error(device_id, "audio_empty", "audio_upload_end received without binary payload", session_id=session_id)
            return
        if session_id != pending.get("session_id"):
            await self._send_error(device_id, "session_expired", "session_id is not active", session_id=session_id)
            return
        expected_bytes = int((pending.get("data") or {}).get("bytes") or 0)
        actual_bytes = len(pending["bytes"])
        if expected_bytes and actual_bytes != expected_bytes:
            await self._send_error(
                device_id,
                "audio_size_mismatch",
                f"audio bytes mismatch: expected {expected_bytes}, got {actual_bytes}",
                session_id=session_id,
            )
            return
        upload_dir = Path(tempfile.gettempdir()) / "pixel-soul-cloud" / "uploads"
        upload_dir.mkdir(parents=True, exist_ok=True)
        path = upload_dir / f"{device_id}_{int(time.time() * 1000)}.pcm"
        path.write_bytes(bytes(pending["bytes"]))
        response = await asyncio.to_thread(self.session_manager.handle_audio, SessionAudioRequest(
            audio_ref=str(path),
            workspace="cloud_ws_device",
            device_id=device_id,
            session_id=session_id,
            metadata={"audio_format": pending.get("data") or {}, "source": "ws_audio_upload"},
        ))
        if not response.get("ok"):
            error = response.get("error") if isinstance(response.get("error"), dict) else {}
            await self._send_error(device_id, str(error.get("code") or "audio_error").lower(), str(error.get("message") or ""), session_id=session_id)

    def _cleanup_upload_timeouts(self) -> None:
        now = time.monotonic()
        expired = [
            device_id for device_id, pending in self._pending_uploads.items()
            if now - float(pending.get("started_at") or now) > self.audio_upload_timeout_seconds
        ]
        for device_id in expired:
            self._pending_uploads.pop(device_id, None)

    async def _send_config_offer(self, device_id: str) -> None:
        event = SessionEvent(
            type="config_offer",
            device_id=device_id,
            session_id=None,
            data=_default_device_config(),
        )
        await self.send_event_async(device_id, event)

    async def _send_config_result(self, device_id: str) -> None:
        await self._send_json_event(device_id, "config_result", _default_device_config())

    async def _send_error(self, device_id: str, code: str, message: str, *, session_id: str | None = None) -> None:
        await self._send_json_event(device_id, "error", {"code": code, "message": message}, session_id=session_id)

    async def _send_json_event(self, device_id: str, event_type: str, data: dict[str, Any], *, session_id: str | None = None) -> None:
        await self.send_event_async(device_id, SessionEvent(type=event_type, device_id=device_id, session_id=session_id, data=data))

    async def handler(self, connection: Any, path: str | None = None) -> None:
        path_value = path or getattr(connection, "path", "")
        parsed = urlparse(path_value)
        if parsed.path not in ("/v1/ws/media", "/v1/ws/device"):
            await connection.close()
            return
        device_id = parse_qs(parsed.query).get("device_id", [""])[0]
        if not device_id:
            device_id = "__pending__:" + str(id(connection))
        await self.register(device_id, connection)
        if self.session_manager is not None:
            self.session_manager.handle_event(SessionEventRequest(
                device_id=device_id,
                session_id=None,
                turn_id=None,
                event_type=DeviceEventType.WS_CONNECTED,
            ))
        try:
            async for message in connection:
                device_id = await self.handle_message(device_id, message, connection)
        finally:
            await self.unregister(device_id, connection)
            if self.session_manager is not None:
                self.session_manager.handle_event(SessionEventRequest(
                    device_id=device_id,
                    session_id=None,
                    turn_id=None,
                    event_type=DeviceEventType.WS_DISCONNECTED,
                ))


async def serve_ws_media(gateway: WebSocketMediaGateway, host: str = "127.0.0.1", port: int = 8001) -> Any:
    try:
        import websockets
    except ModuleNotFoundError as exc:
        raise RuntimeError("websockets package is required for WebSocket Media Plane") from exc
    return await websockets.serve(gateway.handler, host, port)


def _default_device_config() -> dict[str, Any]:
    return {
        "audio": {
            "format": "pcm_s16le",
            "sample_rate": 16000,
            "channels": 1,
            "bits_per_sample": 16,
            "endian": "little",
            "frame_ms": 20,
            "frame_bytes": 640,
            "requires_frame_alignment": False,
            "requires_sample_alignment": True,
        },
        "transport": {
            "ws_device_path": "/v1/ws/device",
            "binary_downlink": True,
            "audio_url_downlink": False,
        },
        "idle_disconnect_seconds": 45,
    }


def _ignore_future_error(future: concurrent.futures.Future) -> None:
    try:
        future.result()
    except Exception:
        return
