#!/usr/bin/env python3
"""Deterministic AI Session WebSocket mock server for device smoke tests."""

from __future__ import annotations

import argparse
import asyncio
import json
import logging
import pathlib
import sys
import wave
from typing import Any


MEDIA_CONFIG = {
    "media_type": "audio",
    "format": "pcm_s16le",
    "sample_rate": 16000,
    "channels": 1,
    "bits_per_sample": 16,
    "gain_db": 0,
}


def load_audio_payload(path: str | None, max_bytes: int) -> bytes:
    if not path:
        return (b"\x00\x00" * 1600)[:max_bytes]

    audio_path = pathlib.Path(path)
    if audio_path.suffix.lower() == ".wav":
        with wave.open(str(audio_path), "rb") as wav:
            payload = wav.readframes(wav.getnframes())
    else:
        payload = audio_path.read_bytes()
    return payload[:max_bytes]


async def send_json(websocket: Any, payload: dict[str, Any]) -> None:
    text = json.dumps(payload, ensure_ascii=False, separators=(",", ":"))
    logging.info("S -> C %s", text)
    await websocket.send(text)


async def send_error(
    websocket: Any,
    *,
    code: str,
    message: str,
    retryable: bool,
    scope: str,
    session_id: str | None = None,
    turn_id: str | None = None,
) -> None:
    payload: dict[str, Any] = {
        "type": "error",
        "code": code,
        "message": message,
        "retryable": retryable,
        "scope": scope,
    }
    if session_id:
        payload["session_id"] = session_id
    if turn_id:
        payload["turn_id"] = turn_id
    await send_json(websocket, payload)


async def close_with_reason(websocket: Any, session_id: str, reason: str) -> None:
    await send_json(
        websocket,
        {
            "type": "session_close",
            "session_id": session_id,
            "reason": reason,
        },
    )
    await websocket.close()


async def handle_session_close(websocket: Any, msg: dict[str, Any], session_id: str) -> bool:
    if msg.get("session_id") == session_id:
        await websocket.close()
        return True

    await send_error(
        websocket,
        code="session_id_mismatch",
        message="session_close session_id does not match active session",
        retryable=False,
        scope="session",
        session_id=session_id,
    )
    return False


def parse_text_frame(raw: Any) -> dict[str, Any] | None:
    if isinstance(raw, bytes):
        return None
    try:
        value = json.loads(raw)
    except json.JSONDecodeError:
        return None
    return value if isinstance(value, dict) else None


async def wait_for_wake_start(websocket: Any, args: argparse.Namespace, session_id: str) -> bool:
    while True:
        raw = await asyncio.wait_for(websocket.recv(), timeout=args.wake_timeout)
        if isinstance(raw, bytes):
            logging.info("C -> S binary before wake: %d bytes", len(raw))
            await send_error(
                websocket,
                code="binary_before_wake",
                message="binary PCM arrived before wake_start",
                retryable=False,
                scope="session",
                session_id=session_id,
            )
            await close_with_reason(websocket, session_id, "protocol_error")
            return False

        msg = parse_text_frame(raw)
        logging.info("C -> S %s", raw)
        if msg is None:
            await send_error(
                websocket,
                code="invalid_json",
                message="expected JSON object",
                retryable=False,
                scope="connection",
                session_id=session_id,
            )
            await close_with_reason(websocket, session_id, "protocol_error")
            return False

        msg_type = msg.get("type")
        if msg_type == "wake_start":
            if msg.get("session_id") != session_id:
                await send_error(
                    websocket,
                    code="session_id_mismatch",
                    message="wake_start session_id does not match active session",
                    retryable=False,
                    scope="session",
                    session_id=session_id,
                )
                await close_with_reason(websocket, session_id, "protocol_error")
                return False
            return True

        if msg_type == "session_close":
            if await handle_session_close(websocket, msg, session_id):
                return False
            continue

        await send_error(
            websocket,
            code="unexpected_message",
            message=f"expected wake_start, got {msg_type}",
            retryable=False,
            scope="session",
            session_id=session_id,
        )
        await close_with_reason(websocket, session_id, "protocol_error")
        return False


async def wait_for_input_audio(websocket: Any, args: argparse.Namespace, session_id: str) -> None:
    count = 0
    while count < args.input_frames_before_turn:
        raw = await asyncio.wait_for(websocket.recv(), timeout=args.input_timeout)
        if isinstance(raw, bytes):
            count += 1
            logging.info("C -> S binary input %d/%d: %d bytes", count, args.input_frames_before_turn, len(raw))
            continue

        msg = parse_text_frame(raw)
        logging.info("C -> S %s", raw)
        if msg and msg.get("type") == "session_close":
            if await handle_session_close(websocket, msg, session_id):
                raise asyncio.CancelledError
            continue


async def keep_session_open_after_busy(websocket: Any, args: argparse.Namespace, session_id: str) -> bool:
    count = 0
    deadline = asyncio.get_running_loop().time() + args.keepalive_after_busy

    while True:
        remaining = deadline - asyncio.get_running_loop().time()
        if remaining <= 0:
            await close_with_reason(websocket, session_id, "no_voice_timeout")
            return False

        try:
            raw = await asyncio.wait_for(websocket.recv(), timeout=remaining)
        except asyncio.TimeoutError:
            await close_with_reason(websocket, session_id, "no_voice_timeout")
            return False

        if isinstance(raw, bytes):
            count += 1
            logging.info("C -> S binary input after busy %d/%d: %d bytes", count, args.input_frames_before_turn, len(raw))
            if count >= args.input_frames_before_turn:
                return True
            continue

        msg = parse_text_frame(raw)
        logging.info("C -> S %s", raw)
        if msg and msg.get("type") == "session_close":
            if await handle_session_close(websocket, msg, session_id):
                return False
            continue


async def run_normal_turn_after_busy(websocket: Any, args: argparse.Namespace, session_id: str, payload: bytes) -> None:
    turn_id = args.turn_id
    await send_json(
        websocket,
        {
            "type": "turn_new",
            "session_id": session_id,
            "turn_id": turn_id,
            "text": args.input_text,
        },
    )
    await asyncio.sleep(args.step_delay)
    await send_json(
        websocket,
        {
            "type": "output_text",
            "session_id": session_id,
            "turn_id": turn_id,
            "text": args.output_text,
            "chunk_index": 0,
        },
    )
    await asyncio.sleep(args.step_delay)
    if payload:
        logging.info("S -> C binary output: %d bytes", len(payload))
        await websocket.send(payload)
    await asyncio.sleep(args.step_delay)
    await send_json(
        websocket,
        {
            "type": "turn_done",
            "session_id": session_id,
            "turn_id": turn_id,
        },
    )


async def run_normal_turn(websocket: Any, args: argparse.Namespace, session_id: str, payload: bytes) -> None:
    await wait_for_input_audio(websocket, args, session_id)
    turn_id = args.turn_id
    await send_json(
        websocket,
        {
            "type": "turn_new",
            "session_id": session_id,
            "turn_id": turn_id,
            "text": args.input_text,
        },
    )
    await asyncio.sleep(args.step_delay)
    await send_json(
        websocket,
        {
            "type": "output_text",
            "session_id": session_id,
            "turn_id": turn_id,
            "text": args.output_text,
            "chunk_index": 0,
        },
    )
    await asyncio.sleep(args.step_delay)
    if payload:
        logging.info("S -> C binary output: %d bytes", len(payload))
        await websocket.send(payload)
    await asyncio.sleep(args.step_delay)
    await send_json(
        websocket,
        {
            "type": "turn_done",
            "session_id": session_id,
            "turn_id": turn_id,
        },
    )


async def handle_client(websocket: Any, args: argparse.Namespace, path: str | None = None) -> None:
    del path
    session_id = args.session_id
    try:
        raw = await asyncio.wait_for(websocket.recv(), timeout=args.start_timeout)
        msg = parse_text_frame(raw)
        logging.info("C -> S %s", raw)
        if msg is None or msg.get("type") != "session_start":
            await send_error(
                websocket,
                code="expected_session_start",
                message="first frame must be session_start",
                retryable=False,
                scope="connection",
            )
            await websocket.close()
            return

        client_id = str(msg.get("client_id") or args.client_id)
        await send_json(
            websocket,
            {
                "type": "session_start_ack",
                "accepted": True,
                "client_id": client_id,
                "session_id": session_id,
                "input_media_config": MEDIA_CONFIG,
                "output_media_config": MEDIA_CONFIG,
            },
        )

        if args.scenario == "idle_close":
            await asyncio.sleep(args.close_delay)
            await close_with_reason(websocket, session_id, "input_audio_idle_timeout")
            return
        if args.scenario == "no_voice_timeout":
            await asyncio.sleep(args.close_delay)
            await close_with_reason(websocket, session_id, "no_voice_timeout")
            return

        woke = await wait_for_wake_start(websocket, args, session_id)
        if not woke:
            return

        if args.scenario == "server_busy":
            await send_error(
                websocket,
                code="server_busy",
                message="mock server busy",
                retryable=True,
                scope="session",
                session_id=session_id,
            )
            if not await keep_session_open_after_busy(websocket, args, session_id):
                return

        payload = load_audio_payload(args.audio_file, args.max_audio_bytes)
        if args.scenario == "server_busy":
            await run_normal_turn_after_busy(websocket, args, session_id, payload)
        else:
            await run_normal_turn(websocket, args, session_id, payload)

        if args.scenario == "normal_close":
            await asyncio.sleep(args.close_delay)
            await close_with_reason(websocket, session_id, "no_voice_timeout")
            return

        while True:
            raw = await websocket.recv()
            if isinstance(raw, bytes):
                logging.info("C -> S binary input: %d bytes", len(raw))
                continue
            msg = parse_text_frame(raw)
            logging.info("C -> S %s", raw)
            if msg and msg.get("type") == "session_close":
                if await handle_session_close(websocket, msg, session_id):
                    return
                continue
    except asyncio.TimeoutError:
        logging.warning("mock scenario timed out")
        await close_with_reason(websocket, session_id, "mock_timeout")
    except asyncio.CancelledError:
        await websocket.close()
    except Exception:
        logging.exception("mock client handler failed")
        await websocket.close()


async def main_async(args: argparse.Namespace) -> None:
    try:
        import websockets
    except ImportError:
        print(
            "Missing dependency: websockets. Install it in the target environment, "
            "for example: python3 -m pip install websockets",
            file=sys.stderr,
        )
        raise SystemExit(2)

    logging.basicConfig(
        level=logging.DEBUG if args.verbose else logging.INFO,
        format="%(asctime)s %(levelname)s %(message)s",
    )

    async def handler(websocket: Any, path: str | None = None) -> None:
        await handle_client(websocket, args, path)

    async with websockets.serve(handler, args.host, args.port, max_size=None):
        logging.info("AI Session mock listening on ws://%s:%d scenario=%s", args.host, args.port, args.scenario)
        await asyncio.Future()


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--host", default="0.0.0.0")
    parser.add_argument("--port", type=int, default=8765)
    parser.add_argument(
        "--scenario",
        choices=("normal", "normal_close", "server_busy", "idle_close", "no_voice_timeout"),
        default="normal",
    )
    parser.add_argument("--client-id", default="mock_client")
    parser.add_argument("--session-id", default="mock_session_001")
    parser.add_argument("--turn-id", default="mock_turn_001")
    parser.add_argument("--input-text", default="mock input")
    parser.add_argument("--output-text", default="mock reply")
    parser.add_argument("--audio-file")
    parser.add_argument("--max-audio-bytes", type=int, default=32000)
    parser.add_argument("--input-frames-before-turn", type=int, default=1)
    parser.add_argument("--start-timeout", type=float, default=10.0)
    parser.add_argument("--wake-timeout", type=float, default=60.0)
    parser.add_argument("--input-timeout", type=float, default=60.0)
    parser.add_argument("--close-delay", type=float, default=1.0)
    parser.add_argument("--step-delay", type=float, default=0.1)
    parser.add_argument("--keepalive-after-busy", type=float, default=5.0)
    parser.add_argument("--verbose", action="store_true")
    return parser.parse_args()


def main() -> None:
    asyncio.run(main_async(parse_args()))


if __name__ == "__main__":
    main()
