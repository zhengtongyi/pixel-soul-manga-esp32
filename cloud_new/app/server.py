from __future__ import annotations

import asyncio
import json
import logging
import os
from typing import Any

from cloud_new.app.factory import create_gateway_from_config_files
from cloud_new.app.gateway import Gateway

try:
    from websockets.exceptions import ConnectionClosed as WebSocketConnectionClosed
except ImportError:  # pragma: no cover - local unit tests may run without websockets
    WebSocketConnectionClosed = None  # type: ignore[assignment]

_DEFAULT_IDLE_TIMEOUT_S = 60.0


class WebSocketTransport:
    """把真实 WebSocket connection 适配成 Gateway 需要的最小收发接口。"""

    def __init__(self, connection: Any) -> None:
        self._connection = connection
        self._closed = False

    async def recv_json(self, timeout_s: float | None = None) -> dict[str, object]:
        frame = await self._recv_frame(timeout_s=timeout_s)
        if not isinstance(frame, str):
            await self._fail("invalid_frame_type", "JSON frame must be text")
            raise ConnectionError("JSON frame must be text")
        try:
            payload = json.loads(frame)
        except json.JSONDecodeError as exc:
            await self._fail("invalid_json", "JSON frame is invalid")
            raise ConnectionError("JSON frame is invalid") from exc
        if not isinstance(payload, dict):
            await self._fail("invalid_json", "JSON frame must be an object")
            raise ConnectionError("JSON frame must be an object")
        return payload

    async def recv_binary(self) -> bytes:
        frame = await self._recv_frame(timeout_s=None)
        if not isinstance(frame, bytes):
            await self._fail("invalid_frame_type", "audio frame must be binary")
            raise ConnectionError("audio frame must be binary")
        return frame

    async def send_json(self, payload: dict[str, object]) -> None:
        try:
            await self._connection.send(json.dumps(payload, ensure_ascii=False, separators=(",", ":")))
        except Exception as exc:
            if _is_websocket_closed(exc):
                raise ConnectionError("websocket closed") from exc
            raise

    async def send_binary(self, payload: bytes) -> None:
        try:
            await self._connection.send(payload)
        except Exception as exc:
            if _is_websocket_closed(exc):
                raise ConnectionError("websocket closed") from exc
            raise

    async def close(self) -> None:
        if self._closed:
            return
        self._closed = True
        try:
            await self._connection.close()
        except Exception as exc:
            if _is_websocket_closed(exc):
                return
            raise

    async def _recv_frame(self, *, timeout_s: float | None) -> object:
        try:
            if timeout_s is None:
                return await self._connection.recv()
            return await asyncio.wait_for(self._connection.recv(), timeout=timeout_s)
        except Exception as exc:
            if _is_websocket_closed(exc):
                raise EOFError("websocket closed") from exc
            raise

    async def _fail(self, code: str, message: str) -> None:
        await self.send_json({"type": "error", "code": code, "message": message})
        await self.close()


async def run_server(gateway: Gateway, *, host: str = "0.0.0.0", port: int = 8765) -> None:
    """启动真实 WebSocket server；此函数常驻直到外部取消任务。"""

    try:
        import websockets
    except ImportError as exc:
        raise RuntimeError("websockets is required: python3 -m pip install websockets") from exc

    async def handle_connection(connection: Any) -> None:
        await gateway.handle_device_ws(WebSocketTransport(connection))

    # ESP-IDF WebSocket 客户端当前不依赖 server ping 保活；关闭默认 ping，避免空闲 AI session 被服务端误关。
    async with websockets.serve(handle_connection, host, port, ping_interval=None):
        await asyncio.Future()


def main() -> None:
    logging.basicConfig(
        level=logging.INFO,
        format="%(asctime)s %(levelname)s %(name)s: %(message)s",
        force=True,
    )
    gateway = create_gateway_from_config_files(idle_timeout_s=_idle_timeout_from_env())
    host = os.environ.get("CLOUD_NEW_HOST", "0.0.0.0")
    port = int(os.environ.get("CLOUD_NEW_PORT", "8765"))
    asyncio.run(run_server(gateway, host=host, port=port))


def _idle_timeout_from_env() -> float | None:
    value = os.environ.get("CLOUD_NEW_IDLE_TIMEOUT_S")
    if value is None or value.strip() == "":
        return _DEFAULT_IDLE_TIMEOUT_S
    if value.strip().lower() in {"0", "none", "off", "false"}:
        return None
    return float(value)


def _is_websocket_closed(exc: Exception) -> bool:
    return WebSocketConnectionClosed is not None and isinstance(exc, WebSocketConnectionClosed)


if __name__ == "__main__":
    main()
