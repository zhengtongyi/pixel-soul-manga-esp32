#!/usr/bin/env python3
"""T08: WebSocketTask oversize text frame reports RX_ERROR and disconnects."""

from __future__ import annotations

import argparse
import asyncio
import pathlib
import subprocess
import threading
import time

import serial

from ws_mock_server import WsMockServer


CASE_ID = "T08_RECV_OVERSIZE_TEXT_ERRORS"
DEVICE_CONNECTED = "TEST_WEBSOCKET_TASK_CONNECT: PASS"
DEVICE_PASS = "TEST_WEBSOCKET_TASK_T08: PASS"
OVERSIZE_TEXT = "x" * 4097


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--device-command", required=True)
    parser.add_argument("--serial-port", default="COM6")
    parser.add_argument("--serial-baud", type=int, default=115200)
    parser.add_argument("--timeout", type=float, default=30.0)
    return parser.parse_args()


def run_device_command(command: str) -> str:
    proc = subprocess.Popen(
        command,
        cwd=pathlib.Path(__file__).resolve().parents[4],
        shell=True,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
    )
    output, _ = proc.communicate()
    if proc.returncode != 0:
        raise AssertionError(f"device command failed with exit code {proc.returncode}\n{output or ''}")
    return output or ""


class SerialLogReader:
    def __init__(self, port: str, baud: int) -> None:
        self._port = port
        self._baud = baud
        self._lines: list[str] = []
        self._stop = threading.Event()
        self._thread: threading.Thread | None = None

    def start(self) -> None:
        self._thread = threading.Thread(target=self._run, daemon=True)
        self._thread.start()

    def stop(self) -> str:
        self._stop.set()
        if self._thread is not None:
            self._thread.join(timeout=2)
        return "".join(self._lines)

    def contains(self, text: str) -> bool:
        return text in "".join(self._lines)

    def _run(self) -> None:
        try:
            with serial.Serial(self._port, self._baud, timeout=0.2) as ser:
                ser.setDTR(False)
                ser.setRTS(False)
                while not self._stop.is_set():
                    data = ser.readline()
                    if data:
                        self._lines.append(data.decode(errors="replace"))
        except Exception as exc:
            self._lines.append(f"SERIAL_LOG_READER_ERROR: {type(exc).__name__}: {exc}\n")


async def wait_serial_contains(reader: SerialLogReader, text: str, timeout: float) -> None:
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if reader.contains(text):
            return
        await asyncio.sleep(0.05)
    raise AssertionError(f"timeout waiting serial text: {text}")


async def main() -> int:
    args = parse_args()
    server = WsMockServer()
    await server.start()
    serial_reader = SerialLogReader(args.serial_port, args.serial_baud)
    device_output = ""
    serial_output = ""
    result = "FAIL"
    reason = ""
    try:
        device_output = run_device_command(args.device_command)
        serial_reader.start()
        try:
            await server.wait_connected(timeout=args.timeout)
        except asyncio.TimeoutError as exc:
            raise AssertionError("timeout waiting connection") from exc
        await wait_serial_contains(serial_reader, DEVICE_CONNECTED, args.timeout)
        await server.send_text(OVERSIZE_TEXT)
        await wait_serial_contains(serial_reader, DEVICE_PASS, args.timeout)
        result = "PASS"
        return 0
    except Exception as exc:
        reason = f"{type(exc).__name__}: {exc}"
        return 1
    finally:
        time.sleep(0.2)
        serial_output = serial_reader.stop()
        await server.stop()
        print(f"CASE: {CASE_ID}")
        print(f"RESULT: {result}")
        print(f"REASON: {reason}")
        print(f"SERVER_FRAMES: {server.frames!r}")
        print("DEVICE_OUTPUT_BEGIN")
        print(device_output.rstrip())
        print("DEVICE_OUTPUT_END")
        print("SERIAL_OUTPUT_BEGIN")
        print(serial_output.rstrip())
        print("SERIAL_OUTPUT_END")


if __name__ == "__main__":
    raise SystemExit(asyncio.run(main()))
