#!/usr/bin/env python3
"""T02: SRService writes VAD speech PCM into shared ringbuf after wake."""

from __future__ import annotations

import argparse
import pathlib
import subprocess
import threading
import time

import serial


CASE_ID = "T02_WAKE_VAD_SPEECH_WRITES_SHARED_RINGBUF"
PASS_MARKER = "TEST_SR_WAKE_RINGBUF: PASS"
FAIL_MARKER = "TEST_SR_WAKE_RINGBUF: FAIL"
WAKE_HINT = "请在测试窗口内先说唤醒词，再继续说一段测试语音；只有 VAD_SPEECH 会写入 ringbuf。"


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--device-command", required=True)
    parser.add_argument("--serial-port", default="COM6")
    parser.add_argument("--serial-baud", type=int, default=115200)
    parser.add_argument("--timeout", type=float, default=45.0)
    return parser.parse_args()


def run_device_command(command: str) -> str:
    proc = subprocess.Popen(
        command,
        cwd=pathlib.Path(__file__).resolve().parents[5],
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


def main() -> int:
    args = parse_args()
    serial_reader = SerialLogReader(args.serial_port, args.serial_baud)
    device_output = ""
    serial_output = ""
    result = "FAIL"
    reason = ""
    try:
        print(WAKE_HINT)
        device_output = run_device_command(args.device_command)
        serial_reader.start()
        deadline = time.monotonic() + args.timeout
        while time.monotonic() < deadline:
            serial_output = "".join(serial_reader._lines)
            if PASS_MARKER in serial_output:
                result = "PASS"
                return 0
            if FAIL_MARKER in serial_output:
                raise AssertionError("device reported SR wake ringbuf failure")
            time.sleep(0.1)
        raise AssertionError("timeout waiting wake ringbuf PASS marker")
    except Exception as exc:
        reason = f"{type(exc).__name__}: {exc}"
        return 1
    finally:
        time.sleep(0.2)
        serial_output = serial_reader.stop()
        print(f"CASE: {CASE_ID}")
        print(f"RESULT: {result}")
        print(f"REASON: {reason}")
        print("DEVICE_OUTPUT_BEGIN")
        print(device_output.rstrip())
        print("DEVICE_OUTPUT_END")
        print("SERIAL_OUTPUT_BEGIN")
        print(serial_output.rstrip())
        print("SERIAL_OUTPUT_END")


if __name__ == "__main__":
    raise SystemExit(main())
