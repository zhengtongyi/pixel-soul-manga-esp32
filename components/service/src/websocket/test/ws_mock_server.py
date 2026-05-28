#!/usr/bin/env python3
"""Minimal WebSocket mock server helpers for WebSocketTask module tests."""

from __future__ import annotations

import asyncio
from dataclasses import dataclass, field
from typing import Any

try:
    import websockets
except ImportError as exc:  # pragma: no cover
    raise SystemExit("Missing dependency: pip install websockets") from exc


@dataclass
class RecordedFrame:
    kind: str
    payload: str | bytes


@dataclass
class WsMockServer:
    host: str = "0.0.0.0"
    port: int = 8765
    path: str = "/ws"
    connected: asyncio.Event = field(default_factory=asyncio.Event)
    frames: list[RecordedFrame] = field(default_factory=list)
    _server: Any = None
    _websocket: Any = None

    async def start(self) -> None:
        self._server = await websockets.serve(self._handle, self.host, self.port)

    async def stop(self) -> None:
        if self._websocket is not None:
            await self._websocket.close()
        if self._server is not None:
            self._server.close()
            await self._server.wait_closed()

    async def wait_connected(self, timeout: float = 5.0) -> None:
        await asyncio.wait_for(self.connected.wait(), timeout=timeout)

    async def send_text(self, payload: str) -> None:
        if self._websocket is None:
            raise AssertionError("No WebSocket client connected")
        await self._websocket.send(payload)

    async def send_binary(self, payload: bytes) -> None:
        if self._websocket is None:
            raise AssertionError("No WebSocket client connected")
        await self._websocket.send(payload)

    async def close_client(self) -> None:
        if self._websocket is None:
            raise AssertionError("No WebSocket client connected")
        await self._websocket.close()

    async def wait_text(self, expected: str, timeout: float = 5.0) -> None:
        deadline = asyncio.get_running_loop().time() + timeout
        while True:
            for frame in self.frames:
                if frame.kind == "text" and frame.payload == expected:
                    return
            remaining = deadline - asyncio.get_running_loop().time()
            if remaining <= 0:
                raise AssertionError(f"Did not receive expected text frame: {expected!r}; frames={self.frames!r}")
            await asyncio.sleep(min(0.05, remaining))

    async def wait_binary(self, expected: bytes, timeout: float = 5.0) -> None:
        deadline = asyncio.get_running_loop().time() + timeout
        while True:
            for frame in self.frames:
                if frame.kind == "binary" and frame.payload == expected:
                    return
            remaining = deadline - asyncio.get_running_loop().time()
            if remaining <= 0:
                raise AssertionError(f"Did not receive expected binary frame: {expected!r}; frames={self.frames!r}")
            await asyncio.sleep(min(0.05, remaining))

    async def _handle(self, websocket: Any) -> None:
        self._websocket = websocket
        self.connected.set()
        try:
            async for message in websocket:
                if isinstance(message, bytes):
                    self.frames.append(RecordedFrame("binary", message))
                else:
                    self.frames.append(RecordedFrame("text", message))
        except websockets.ConnectionClosed:
            return
