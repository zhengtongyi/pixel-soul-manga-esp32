#!/usr/bin/env python3
from __future__ import annotations

import argparse
import hashlib
import json
import os
import sys
import time
from pathlib import Path
from typing import Any
from urllib import error, request


ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "cloud"))

from clients.agent_client.resolver import ResourceResolver


def main() -> int:
    parser = argparse.ArgumentParser(description="Interactive chat client for Hermes OpenAI-compatible gateways.")
    parser.add_argument("--resource", default="hermes-deepseek-v4-flash")
    parser.add_argument("--session-id", default="manual-weather-mock")
    parser.add_argument("--user-id", default="manual-user")
    parser.add_argument("--device-id", default="manual-device")
    parser.add_argument("--timeout-ms", type=int, default=None)
    parser.add_argument("--model", default=None)
    parser.add_argument("--system", default=None)
    parser.add_argument("--no-stream", action="store_true")
    parser.add_argument("--root", default=str(ROOT))
    args = parser.parse_args()

    root = Path(args.root)
    resolver = ResourceResolver(root / "cloud" / "configs" / "resources.json")
    endpoint = resolver.resolve("agent", args.resource)
    if endpoint.options.get("api_format") != "openai_chat":
        raise SystemExit(f"resource is not openai_chat: {args.resource}")

    model = args.model or endpoint.model or "hermes-agent"
    timeout = (args.timeout_ms or endpoint.timeout_ms) / 1000
    headers = {
        "Content-Type": "application/json",
        "Authorization": f"Bearer {_resolve_api_key(root, endpoint.options.get('api_key_env'))}",
        "X-Hermes-Session-Id": _derive_session_id(args.user_id, args.device_id, args.session_id),
    }
    messages: list[dict[str, str]] = []
    if args.system:
        messages.append({"role": "system", "content": args.system})

    print(f"resource: {endpoint.resource_id}")
    print(f"model:    {model}")
    print(f"url:      {endpoint.url}")
    print(f"session:  {args.session_id}")
    print("commands: /exit, /reset, /history")

    while True:
        try:
            text = input("\n你> ").strip()
        except (EOFError, KeyboardInterrupt):
            print()
            return 0
        if not text:
            continue
        if text in {"/exit", "/quit"}:
            return 0
        if text == "/reset":
            messages = [{"role": "system", "content": args.system}] if args.system else []
            print("history reset")
            continue
        if text == "/history":
            print(json.dumps(messages, ensure_ascii=False, indent=2))
            continue

        messages.append({"role": "user", "content": text})
        body = {
            "model": model,
            "messages": messages,
            "stream": not args.no_stream,
        }
        t_start = time.monotonic()
        try:
            if args.no_stream:
                answer, timings = _post_once(endpoint.url, headers, body, timeout, t_start)
            else:
                answer, timings = _post_stream(endpoint.url, headers, body, timeout, t_start)
        except Exception:
            messages.pop()
            raise
        messages.append({"role": "assistant", "content": answer})
        print(f"\n[ttfb={timings.get('ttfb_ms', 0):.0f}ms ttft={timings.get('ttft_ms', 0):.0f}ms e2e={timings.get('e2e_ms', 0):.0f}ms]")


def _post_once(
    url: str,
    headers: dict[str, str],
    body: dict[str, Any],
    timeout: float,
    t_start: float,
) -> tuple[str, dict[str, float]]:
    payload = json.dumps(body, ensure_ascii=False).encode("utf-8")
    req = request.Request(url, data=payload, headers=headers, method="POST")
    try:
        with request.urlopen(req, timeout=timeout) as resp:
            t_headers = time.monotonic()
            raw = resp.read()
    except error.HTTPError as exc:
        detail = exc.read().decode("utf-8", errors="replace")
        raise RuntimeError(f"HTTP {exc.code}: {detail}") from exc
    t_done = time.monotonic()
    data = json.loads(raw.decode("utf-8"))
    answer = _extract_answer(data)
    print(f"\nAI> {answer}")
    return answer, {
        "ttfb_ms": (t_headers - t_start) * 1000,
        "ttft_ms": (t_done - t_start) * 1000,
        "e2e_ms": (t_done - t_start) * 1000,
    }


def _post_stream(
    url: str,
    headers: dict[str, str],
    body: dict[str, Any],
    timeout: float,
    t_start: float,
) -> tuple[str, dict[str, float]]:
    payload = json.dumps(body, ensure_ascii=False).encode("utf-8")
    req = request.Request(url, data=payload, headers=headers, method="POST")
    answer = ""
    ttft_ms: float | None = None
    try:
        with request.urlopen(req, timeout=timeout) as resp:
            t_headers = time.monotonic()
            print("\nAI> ", end="", flush=True)
            for raw_line in resp:
                line = raw_line.decode("utf-8", errors="replace").strip()
                if not line.startswith("data:"):
                    continue
                data_text = line[5:].strip()
                if data_text == "[DONE]":
                    break
                try:
                    data = json.loads(data_text)
                except json.JSONDecodeError:
                    continue
                delta = _extract_delta(data)
                if not delta:
                    continue
                if ttft_ms is None:
                    ttft_ms = (time.monotonic() - t_start) * 1000
                answer += delta
                print(delta, end="", flush=True)
    except error.HTTPError as exc:
        detail = exc.read().decode("utf-8", errors="replace")
        raise RuntimeError(f"HTTP {exc.code}: {detail}") from exc
    t_done = time.monotonic()
    return answer, {
        "ttfb_ms": (t_headers - t_start) * 1000,
        "ttft_ms": ttft_ms or 0,
        "e2e_ms": (t_done - t_start) * 1000,
    }


def _extract_delta(data: dict[str, Any]) -> str:
    choices = data.get("choices")
    if isinstance(choices, list) and choices:
        first = choices[0]
        if isinstance(first, dict):
            delta = first.get("delta")
            if isinstance(delta, dict) and isinstance(delta.get("content"), str):
                return delta["content"]
            if isinstance(first.get("text"), str):
                return first["text"]
    return ""


def _extract_answer(data: dict[str, Any]) -> str:
    choices = data.get("choices")
    if isinstance(choices, list) and choices:
        first = choices[0]
        if isinstance(first, dict):
            message = first.get("message")
            if isinstance(message, dict) and isinstance(message.get("content"), str):
                return message["content"]
            if isinstance(first.get("text"), str):
                return first["text"]
    for key in ("summary", "content", "text", "response", "output"):
        value = data.get(key)
        if isinstance(value, str):
            return value
    return json.dumps(data, ensure_ascii=False)


def _resolve_api_key(root: Path, name: Any) -> str:
    if not isinstance(name, str) or not name:
        return ""
    value = os.environ.get(name)
    if value:
        return value
    env_path = root / "cloud" / "configs" / "agent.env"
    for line in env_path.read_text(encoding="utf-8").splitlines():
        if line.startswith(f"{name}="):
            return line.split("=", 1)[1].strip()
    return ""


def _derive_session_id(user_id: str, device_id: str, session_id: str) -> str:
    return hashlib.sha256(f"{user_id}:{device_id}:{session_id}".encode("utf-8")).hexdigest()


if __name__ == "__main__":
    raise SystemExit(main())
