#!/usr/bin/env python3
"""Scripted Session-only WebSocket mock server for ESP32 smoke scenarios."""

from __future__ import annotations

import argparse
import asyncio
import json
import sys
import time
from pathlib import Path
from typing import Any


MEDIA_CONFIG = {
    "media_type": "audio",
    "format": "pcm_s16le",
    "sample_rate": 16000,
    "channels": 1,
    "bits_per_sample": 16,
}


class ScenarioError(Exception):
    pass


class Timeline:
    def __init__(self, log_file: Path | None) -> None:
        self._log_file = log_file
        self._fh = None
        if log_file is not None:
            log_file.parent.mkdir(parents=True, exist_ok=True)
            self._fh = log_file.open("a", encoding="utf-8")

    def close(self) -> None:
        if self._fh is not None:
            self._fh.close()
            self._fh = None

    def log(self, scenario: str, event: str, **fields: Any) -> None:
        item = {
            "ts": time.strftime("%Y-%m-%dT%H:%M:%S"),
            "scenario": scenario,
            "event": event,
            **fields,
        }
        line = json.dumps(item, ensure_ascii=False, sort_keys=True)
        print(line, flush=True)
        if self._fh is not None:
            self._fh.write(line + "\n")
            self._fh.flush()


class SessionScenarioServer:
    def __init__(self, timeline: Timeline, strict_wake_gate: bool) -> None:
        self.timeline = timeline
        self.strict_wake_gate = strict_wake_gate

    async def handle(self, websocket: Any) -> None:
        scenario = "unknown"
        session_id = "sess_unknown"
        wake_seen = False
        try:
            first = await asyncio.wait_for(websocket.recv(), timeout=10)
            if not isinstance(first, str):
                raise ScenarioError("first frame is not session_start text")
            msg = self.parse_json(first)
            if msg.get("type") != "session_start":
                raise ScenarioError("first frame is not session_start")

            scenario = str(msg.get("client_id") or "unknown")
            session_id = self.session_id_for(scenario)
            self.timeline.log(scenario, "rx_text", type="session_start", client_id=scenario)
            await self.send_json(websocket, scenario, self.session_start_ack(scenario, session_id))

            if scenario == "session_01_handshake_wake_gate":
                wake_seen = await self.expect_wake(websocket, scenario, session_id, wake_seen)
                await self.expect_binary(websocket, scenario, wake_seen)
                await self.send_json(websocket, scenario, self.turn_new(session_id, "turn_gate", "gate ok"))
                await self.wait_client_close(websocket, scenario, session_id)
            elif scenario == "session_02_single_turn":
                wake_seen = await self.expect_wake(websocket, scenario, session_id, wake_seen)
                await self.send_turn(websocket, scenario, session_id, "turn_001")
                await self.wait_client_close(websocket, scenario, session_id)
            elif scenario == "session_03_multi_turn_same_session":
                wake_seen = await self.expect_wake(websocket, scenario, session_id, wake_seen)
                await self.send_turn(websocket, scenario, session_id, "turn_001")
                await self.send_turn(websocket, scenario, session_id, "turn_002")
                await self.wait_client_close(websocket, scenario, session_id)
            elif scenario == "session_04_turn_replacement":
                wake_seen = await self.expect_wake(websocket, scenario, session_id, wake_seen)
                await self.send_json(websocket, scenario, self.turn_new(session_id, "turn_001", "first"))
                await self.send_json(websocket, scenario, self.output_text(session_id, "turn_001", "reply one"))
                await self.send_json(websocket, scenario, self.turn_new(session_id, "turn_002", "replacement"))
                await self.send_json(websocket, scenario, self.turn_done(session_id, "turn_001"))
                await self.send_json(websocket, scenario, self.output_text(session_id, "turn_002", "reply two"))
                await self.send_json(websocket, scenario, self.turn_done(session_id, "turn_002"))
                await self.wait_client_close(websocket, scenario, session_id)
            elif scenario == "session_05_server_busy_keep_active":
                wake_seen = await self.expect_wake(websocket, scenario, session_id, wake_seen)
                await self.send_json(websocket, scenario, self.server_busy(session_id))
                await self.send_turn(websocket, scenario, session_id, "turn_001")
                await self.wait_client_close(websocket, scenario, session_id)
            elif scenario == "session_06_server_idle_close":
                wake_seen = await self.expect_wake(websocket, scenario, session_id, wake_seen)
                await asyncio.sleep(0.3)
                await self.send_json(websocket, scenario, self.session_close(session_id, "input_audio_idle_timeout"))
                await websocket.close()
                self.timeline.log(scenario, "ws_close", reason="input_audio_idle_timeout")
            elif scenario == "session_07_client_server_message_timeout":
                wake_seen = await self.expect_wake(websocket, scenario, session_id, wake_seen)
                await self.wait_client_close(websocket, scenario, session_id, expected_reason="server_message_timeout", timeout=8)
            elif scenario == "session_08_client_stop":
                wake_seen = await self.expect_wake(websocket, scenario, session_id, wake_seen)
                await self.wait_client_close(websocket, scenario, session_id, expected_reason="client_request")
            else:
                await self.send_json(websocket, scenario, self.error(session_id, "unsupported_message_type", "unsupported scenario", False, "connection"))
                raise ScenarioError(f"unsupported scenario {scenario}")

            self.timeline.log(scenario, "scenario_done", session_id=session_id, wake_seen=wake_seen)
        except Exception as exc:
            self.timeline.log(scenario, "scenario_fail", error=f"{type(exc).__name__}: {exc}", session_id=session_id)
            try:
                await websocket.close()
            except Exception:
                pass

    async def expect_wake(self, websocket: Any, scenario: str, session_id: str, wake_seen: bool) -> bool:
        msg = await self.recv_json(websocket, scenario, wake_seen, timeout=5)
        if msg.get("type") != "wake_start":
            raise ScenarioError(f"expected wake_start, got {msg.get('type')}")
        if msg.get("session_id") != session_id:
            raise ScenarioError("wake_start session_id mismatch")
        self.timeline.log(scenario, "rx_text", type="wake_start", session_id=session_id)
        return True

    async def expect_binary(self, websocket: Any, scenario: str, wake_seen: bool) -> bytes:
        while True:
            frame = await asyncio.wait_for(websocket.recv(), timeout=5)
            if isinstance(frame, bytes):
                if self.strict_wake_gate and not wake_seen:
                    await self.send_json(websocket, scenario, self.error("", "binary_before_wake", "binary before wake_start", False, "session"))
                    raise ScenarioError("binary before wake_start")
                self.timeline.log(scenario, "rx_binary", bytes=len(frame))
                return frame
            msg = self.parse_json(frame)
            self.timeline.log(scenario, "rx_text", type=msg.get("type", "unknown"))

    async def recv_json(self, websocket: Any, scenario: str, wake_seen: bool, timeout: float = 5) -> dict[str, Any]:
        while True:
            frame = await asyncio.wait_for(websocket.recv(), timeout=timeout)
            if isinstance(frame, bytes):
                if self.strict_wake_gate and not wake_seen:
                    await self.send_json(websocket, scenario, self.error("", "binary_before_wake", "binary before wake_start", False, "session"))
                    raise ScenarioError("binary before wake_start")
                self.timeline.log(scenario, "rx_binary", bytes=len(frame))
                continue
            return self.parse_json(frame)

    async def wait_client_close(
        self,
        websocket: Any,
        scenario: str,
        session_id: str,
        expected_reason: str | None = None,
        timeout: float = 5,
    ) -> None:
        deadline = time.monotonic() + timeout
        while True:
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                raise ScenarioError("timeout waiting client session_close")
            frame = await asyncio.wait_for(websocket.recv(), timeout=remaining)
            if isinstance(frame, bytes):
                self.timeline.log(scenario, "rx_binary", bytes=len(frame))
                continue
            msg = self.parse_json(frame)
            msg_type = msg.get("type")
            self.timeline.log(scenario, "rx_text", type=msg_type, reason=msg.get("reason"))
            if msg_type != "session_close":
                continue
            if msg.get("session_id") != session_id:
                raise ScenarioError("client session_close session_id mismatch")
            if expected_reason is not None and msg.get("reason") != expected_reason:
                raise ScenarioError(f"expected close reason {expected_reason}, got {msg.get('reason')}")
            await websocket.close()
            self.timeline.log(scenario, "ws_close", reason=msg.get("reason"))
            return

    async def send_turn(self, websocket: Any, scenario: str, session_id: str, turn_id: str) -> None:
        await self.send_json(websocket, scenario, self.turn_new(session_id, turn_id, f"text {turn_id}"))
        await self.send_json(websocket, scenario, self.output_text(session_id, turn_id, f"reply {turn_id}"))
        await self.send_json(websocket, scenario, self.turn_done(session_id, turn_id))

    async def send_json(self, websocket: Any, scenario: str, payload: dict[str, Any]) -> None:
        await websocket.send(json.dumps(payload, ensure_ascii=False, separators=(",", ":")))
        self.timeline.log(scenario, "tx_text", type=payload.get("type"), session_id=payload.get("session_id"), turn_id=payload.get("turn_id"), reason=payload.get("reason"), code=payload.get("code"))

    @staticmethod
    def parse_json(text: str) -> dict[str, Any]:
        value = json.loads(text)
        if not isinstance(value, dict):
            raise ScenarioError("text frame is not JSON object")
        return value

    @staticmethod
    def session_id_for(scenario: str) -> str:
        if scenario.startswith("session_") and len(scenario) >= len("session_01"):
            return "sess_" + scenario.split("_", 2)[1]
        return "sess_unknown"

    @staticmethod
    def session_start_ack(client_id: str, session_id: str) -> dict[str, Any]:
        return {
            "type": "session_start_ack",
            "accepted": True,
            "client_id": client_id,
            "session_id": session_id,
            "trace_id": "mock_session_start_ack",
            "input_media_config": MEDIA_CONFIG,
            "output_media_config": MEDIA_CONFIG,
        }

    @staticmethod
    def turn_new(session_id: str, turn_id: str, text: str) -> dict[str, Any]:
        return {
            "type": "turn_new",
            "session_id": session_id,
            "turn_id": turn_id,
            "trace_id": "mock_turn_new",
            "data": {"text": text, "confidence": 0.95},
        }

    @staticmethod
    def output_text(session_id: str, turn_id: str, text: str) -> dict[str, Any]:
        return {
            "type": "output_text",
            "session_id": session_id,
            "turn_id": turn_id,
            "trace_id": "mock_output_text",
            "chunk_index": 0,
            "text": text,
        }

    @staticmethod
    def turn_done(session_id: str, turn_id: str) -> dict[str, Any]:
        return {
            "type": "turn_done",
            "session_id": session_id,
            "turn_id": turn_id,
            "trace_id": "mock_turn_done",
            "output_text_chunks": 1,
            "output_binary_chunks": 0,
        }

    @staticmethod
    def session_close(session_id: str, reason: str) -> dict[str, Any]:
        return {
            "type": "session_close",
            "session_id": session_id,
            "trace_id": "mock_session_close",
            "reason": reason,
        }

    @staticmethod
    def server_busy(session_id: str) -> dict[str, Any]:
        return SessionScenarioServer.error(session_id, "server_busy", "server busy", True, "session")

    @staticmethod
    def error(session_id: str, code: str, message: str, retryable: bool, scope: str) -> dict[str, Any]:
        payload: dict[str, Any] = {
            "type": "error",
            "code": code,
            "message": message,
            "retryable": retryable,
            "scope": scope,
            "trace_id": "mock_error",
        }
        if session_id:
            payload["session_id"] = session_id
        return payload


async def run_server(args: argparse.Namespace) -> None:
    try:
        import websockets
    except ImportError as exc:
        raise SystemExit("Python package 'websockets' is required. Install it in the active Python environment.") from exc

    timeline = Timeline(Path(args.log_file) if args.log_file else None)
    server = SessionScenarioServer(timeline, strict_wake_gate=not args.allow_binary_before_wake)
    try:
        async with websockets.serve(server.handle, args.host, args.port, ping_interval=None):
            timeline.log("server", "listening", host=args.host, port=args.port)
            await asyncio.Future()
    finally:
        timeline.close()


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description="Session-only scripted WebSocket mock server.")
    parser.add_argument("--host", default="0.0.0.0", help="Listen host. Default: 0.0.0.0")
    parser.add_argument("--port", type=int, default=8781, help="Listen port. Default: 8781")
    parser.add_argument("--log-file", default="", help="Optional JSONL timeline log path.")
    parser.add_argument("--allow-binary-before-wake", action="store_true", help="Disable strict wake gate checks.")
    return parser


def main(argv: list[str]) -> int:
    args = build_parser().parse_args(argv)
    try:
        asyncio.run(run_server(args))
    except KeyboardInterrupt:
        return 0
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
