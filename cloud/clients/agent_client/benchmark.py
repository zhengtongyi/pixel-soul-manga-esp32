from __future__ import annotations

import argparse
import json
import math
import os
import re
import socket
import subprocess
import sys
import time
from dataclasses import dataclass
from datetime import datetime
from pathlib import Path
from typing import Any

from .client import AgentClient
from .resolver import ResourceEndpoint, ResourceResolver


DEFAULT_RESOURCE_IDS = [
    "hermes-qwen-bailian",
    "hermes-gemini-cliproxy",
    "hermes-deepseek-dev",
    "hermes-modelscope-qwen-coder",
]

SUITE_ORDER = ["base", "weather_mock", "multi_turn", "weather_real"]
VALID_SUITES = set(SUITE_ORDER) | {"all"}


@dataclass(frozen=True)
class BenchmarkPaths:
    root: Path
    config_path: Path
    cases_path: Path
    report_root: Path
    workspace: Path


def default_paths(root: Path) -> BenchmarkPaths:
    return BenchmarkPaths(
        root=root,
        config_path=root / "cloud" / "configs" / "resources.json",
        cases_path=root / "cloud" / "configs" / "hermes_benchmark_cases.json",
        report_root=root / "cloud" / "reports" / "hermes_benchmark",
        workspace=root,
    )


def load_cases(path: Path) -> list[dict[str, Any]]:
    data = json.loads(path.read_text(encoding="utf-8"))
    cases = data.get("cases")
    if not isinstance(cases, list) or not cases:
        raise ValueError(f"cases must be a non-empty list: {path}")
    return cases


def select_suites(suite: str) -> list[str]:
    if suite not in VALID_SUITES:
        raise ValueError(f"unsupported suite: {suite}")
    return list(SUITE_ORDER) if suite == "all" else [suite]


def filter_cases(cases: list[dict[str, Any]], suites: list[str]) -> list[dict[str, Any]]:
    selected = []
    suite_set = set(suites)
    for case in cases:
        case_suite = case.get("suite") or "base"
        if case_suite in suite_set:
            copied = dict(case)
            copied["suite"] = case_suite
            selected.append(copied)
    return selected


def hermes_resource_ids(resolver: ResourceResolver, requested: list[str] | None = None) -> list[str]:
    if requested:
        return requested
    available = resolver._config["resources"]["agent"]["items"]
    return [resource_id for resource_id in DEFAULT_RESOURCE_IDS if resource_id in available]


def run_benchmark(
    *,
    paths: BenchmarkPaths,
    resource_ids: list[str] | None = None,
    warm_runs: int = 5,
    cold_runs: int = 3,
    idle_runs: int = 3,
    idle_minutes: float = 5.0,
    include_cold: bool = True,
    include_idle: bool = True,
    timeout_ms: int | None = None,
    suite: str = "base",
    weather_provider: str = "open_meteo",
    weather_mock_scenario: str = "normal",
    restart_with_env: bool = False,
    hermes_bin: Path = Path("/root/.local/bin/hermes"),
    hermes_profiles_dir: Path = Path("/root/.hermes/profiles"),
) -> Path:
    resolver = ResourceResolver(paths.config_path)
    selected_suites = select_suites(suite)
    cases = filter_cases(load_cases(paths.cases_path), selected_suites)
    cases = attach_weather_baselines(
        cases,
        paths.root / "cloud" / "clients" / "agent_client" / "hermes" / "skills" / "productivity" / "local-weather" / "scripts" / "weather.py",
        provider=weather_provider,
        mock_scenario=weather_mock_scenario,
    )
    selected_ids = hermes_resource_ids(resolver, resource_ids)
    if not selected_ids:
        raise RuntimeError("no Hermes resources selected")

    run_dir = paths.report_root / datetime.now().strftime("%Y%m%d-%H%M%S")
    run_dir.mkdir(parents=True, exist_ok=False)
    log_dir = run_dir / "logs"
    log_dir.mkdir()
    runs_path = run_dir / "runs.jsonl"

    with runs_path.open("w", encoding="utf-8") as out:
        for resource_id in selected_ids:
            endpoint = resolver.resolve("agent", resource_id)
            profile = _profile_name(endpoint)
            for active_suite in selected_suites:
                suite_cases = [case for case in cases if case.get("suite") == active_suite]
                if not suite_cases:
                    continue
                for case in suite_cases:
                    case_env = case_weather_env(case, active_suite, weather_provider, weather_mock_scenario)
                    if restart_with_env and case_env:
                        restart_profile(
                            profile=profile,
                            port=_profile_port(endpoint),
                            hermes_bin=hermes_bin,
                            profiles_dir=hermes_profiles_dir,
                            extra_env=case_env,
                        )
                    for run_index in range(warm_runs):
                        records = run_case_or_conversation(
                            resolver=resolver,
                            endpoint=endpoint,
                            case=case,
                            phase="warm",
                            run_index=run_index,
                            workspace=paths.workspace,
                            timeout_ms=timeout_ms,
                            log_dir=log_dir,
                            hermes_profiles_dir=hermes_profiles_dir,
                        )
                        write_records(out, records)

                if include_cold and active_suite != "weather_real":
                    suite_env = suite_weather_env(active_suite, weather_provider, weather_mock_scenario)
                    restart = restart_profile(
                        profile=profile,
                        port=_profile_port(endpoint),
                        hermes_bin=hermes_bin,
                        profiles_dir=hermes_profiles_dir,
                        extra_env=suite_env if restart_with_env else None,
                    )
                    for run_index in range(cold_runs):
                        record = run_case(
                            resolver=resolver,
                            endpoint=endpoint,
                            case=_cold_probe_case(active_suite),
                            phase="cold",
                            run_index=run_index,
                            workspace=paths.workspace,
                            timeout_ms=timeout_ms,
                            log_dir=log_dir,
                            hermes_profiles_dir=hermes_profiles_dir,
                        )
                        record["gateway_restart_ms"] = restart["restart_ms"]
                        record["gateway_old_pid"] = restart["old_pid"]
                        record["gateway_new_pid"] = restart["new_pid"]
                        write_records(out, [record])

        if include_idle:
            time.sleep(max(0.0, idle_minutes) * 60)
            for resource_id in selected_ids:
                endpoint = resolver.resolve("agent", resource_id)
                for run_index in range(idle_runs):
                    record = run_case(
                        resolver=resolver,
                        endpoint=endpoint,
                        case=_idle_probe_case(),
                        phase="idle_5m",
                        run_index=run_index,
                        workspace=paths.workspace,
                        timeout_ms=timeout_ms,
                        log_dir=log_dir,
                        hermes_profiles_dir=hermes_profiles_dir,
                    )
                    record["idle_minutes"] = idle_minutes
                    write_records(out, [record])

    records = read_jsonl(runs_path)
    summary = summarize_records(records)
    (run_dir / "summary.json").write_text(json.dumps(summary, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    (run_dir / "summary.md").write_text(render_summary_markdown(summary), encoding="utf-8")
    return run_dir


def run_case(
    *,
    resolver: ResourceResolver,
    endpoint: ResourceEndpoint,
    case: dict[str, Any],
    phase: str,
    run_index: int,
    workspace: Path,
    timeout_ms: int | None = None,
    session_id: str | None = None,
    conversation_id: str | None = None,
    turn_index: int | None = None,
    log_dir: Path | None = None,
    hermes_profiles_dir: Path = Path("/root/.hermes/profiles"),
) -> dict[str, Any]:
    prompt = str(case["prompt"])
    client = AgentClient(resolver, resource_id=endpoint.resource_id, timeout_ms=timeout_ms)
    profile = _profile_name(endpoint)
    gateway_log = hermes_profiles_dir / profile / "gateway.out"
    log_start = file_size(gateway_log)
    t_start = time.monotonic()
    text = ""
    first_token_ms = None
    ttfb_ms = None
    response_bytes = 0
    error_type = ""
    error_message = ""
    timeout = False
    status = "completed"
    try:
        for event in client.run_streaming(
            prompt,
            str(workspace),
            mode="session",
            session_id=session_id,
        ):
            if event.get("delta"):
                text += str(event["delta"])
            if first_token_ms is None and isinstance(event.get("first_token_ms"), (int, float)):
                first_token_ms = float(event["first_token_ms"])
            if event.get("done"):
                text = str(event.get("full_text") or text)
                if isinstance(event.get("ttfb_ms"), (int, float)):
                    ttfb_ms = float(event["ttfb_ms"])
                if isinstance(event.get("response_bytes"), int):
                    response_bytes = int(event["response_bytes"])
    except TimeoutError as exc:
        status = "error"
        timeout = True
        error_type = exc.__class__.__name__
        error_message = str(exc)
    except Exception as exc:
        status = "error"
        error_type = exc.__class__.__name__
        error_message = str(exc)

    e2e_ms = (time.monotonic() - t_start) * 1000
    score = score_response(case, text, status == "completed")
    gateway_trace = capture_gateway_trace(
        gateway_log,
        start_offset=log_start,
        log_dir=log_dir,
        record_name=record_log_name(endpoint.resource_id, case["case_id"], phase, run_index, turn_index),
        prompt=prompt,
        response_text=text,
    )
    return {
        "resource_id": endpoint.resource_id,
        "profile": profile,
        "model": endpoint.model,
        "case_id": case["case_id"],
        "suite": case.get("suite") or "base",
        "category": case.get("category", ""),
        "conversation_id": conversation_id,
        "turn_index": turn_index,
        "prompt": prompt,
        "phase": phase,
        "run_index": run_index,
        "status": status,
        "summary": text,
        "success_score": score["success_score"],
        "instruction_followed": score["instruction_followed"],
        "tool_expected": bool(case.get("tool_expected")),
        "tool_result_used": score["tool_result_used"],
        "weather_provider": case.get("weather_provider"),
        "weather_mock_scenario": case.get("weather_mock_scenario"),
        "ttfb_ms": ttfb_ms,
        "ttft_ms": first_token_ms,
        "ttft_available": first_token_ms is not None,
        "e2e_ms": e2e_ms,
        "response_bytes": response_bytes,
        "timeout": timeout,
        "error_type": error_type,
        "error_message": error_message,
        "external_error": bool(score.get("external_error")),
        **gateway_trace,
        "notes": score.get("notes", ""),
    }


def run_case_or_conversation(
    *,
    resolver: ResourceResolver,
    endpoint: ResourceEndpoint,
    case: dict[str, Any],
    phase: str,
    run_index: int,
    workspace: Path,
    timeout_ms: int | None = None,
    log_dir: Path | None = None,
    hermes_profiles_dir: Path = Path("/root/.hermes/profiles"),
) -> list[dict[str, Any]]:
    turns = case.get("turns")
    if not isinstance(turns, list):
        return [run_case(
            resolver=resolver,
            endpoint=endpoint,
            case=case,
            phase=phase,
            run_index=run_index,
            workspace=workspace,
            timeout_ms=timeout_ms,
            log_dir=log_dir,
            hermes_profiles_dir=hermes_profiles_dir,
        )]

    conversation_id = f"{case['case_id']}-{endpoint.resource_id}-{phase}-{run_index}"
    records = []
    for index, turn in enumerate(turns):
        turn_case = dict(case)
        turn_case["case_id"] = f"{case['case_id']}_turn_{index + 1:02d}"
        turn_case["prompt"] = turn["prompt"]
        for key in (
            "scoring",
            "expected_exact",
            "required_json_keys",
            "must_contain",
            "tool_expected",
            "required_prefix",
            "weather_baseline",
            "weather_day_index",
        ):
            if key in turn:
                turn_case[key] = turn[key]
        records.append(run_case(
            resolver=resolver,
            endpoint=endpoint,
            case=turn_case,
            phase=phase,
            run_index=run_index,
            workspace=workspace,
            timeout_ms=timeout_ms,
            session_id=conversation_id,
            conversation_id=conversation_id,
            turn_index=index,
            log_dir=log_dir,
            hermes_profiles_dir=hermes_profiles_dir,
        ))
    return records


def write_records(out, records: list[dict[str, Any]]) -> None:
    for record in records:
        out.write(json.dumps(record, ensure_ascii=False) + "\n")
    out.flush()


def file_size(path: Path) -> int:
    try:
        return path.stat().st_size
    except FileNotFoundError:
        return 0


def capture_gateway_trace(
    path: Path,
    *,
    start_offset: int,
    log_dir: Path | None,
    record_name: str,
    prompt: str,
    response_text: str,
) -> dict[str, Any]:
    time.sleep(0.1)
    log_text = read_file_tail_from(path, start_offset)
    combined = f"{log_text}\n{response_text}"
    lower = combined.lower()
    trace = {
        "mentions_local_weather": "local-weather" in lower,
        "mentions_weather_py": "weather.py" in lower,
        "mentions_mock_weather": "mock-weather" in lower,
        "mentions_weather_provider": "weather_provider" in lower or "WEATHER_PROVIDER" in combined,
        "contains_skill_markup": "<function=" in combined or "skill_view" in lower,
        "mentions_tool_failure": any(word in lower for word in ("tool failed", "工具失败", "bad gateway", "not found", "未找到", "error")),
    }
    log_ref = None
    test_log_text = render_test_log(
        prompt=prompt,
        response_text=response_text,
        gateway_delta=log_text,
        trace=trace,
    )
    if log_dir is not None:
        log_path = log_dir / f"{record_name}.log"
        log_path.write_text(test_log_text, encoding="utf-8", errors="replace")
        log_ref = log_path.relative_to(log_dir.parent).as_posix()
    return {
        "gateway_log_ref": log_ref,
        "gateway_log_bytes": len(log_text.encode("utf-8")),
        "test_log_bytes": len(test_log_text.encode("utf-8")),
        "tool_trace": trace,
    }


def render_test_log(*, prompt: str, response_text: str, gateway_delta: str, trace: dict[str, Any]) -> str:
    return "\n".join([
        "# Hermes Benchmark Request Log",
        "",
        "## Prompt",
        prompt,
        "",
        "## Response",
        response_text,
        "",
        "## Gateway Delta",
        gateway_delta or "<empty>",
        "",
        "## Trace Flags",
        json.dumps(trace, ensure_ascii=False, indent=2),
        "",
    ])


def read_file_tail_from(path: Path, start_offset: int) -> str:
    try:
        with path.open("rb") as handle:
            handle.seek(max(0, start_offset))
            return handle.read().decode("utf-8", errors="replace")
    except FileNotFoundError:
        return ""


def record_log_name(resource_id: str, case_id: str, phase: str, run_index: int, turn_index: int | None) -> str:
    suffix = f"turn{turn_index:02d}" if turn_index is not None else "single"
    raw = f"{resource_id}_{case_id}_{phase}_{run_index:03d}_{suffix}"
    return re.sub(r"[^A-Za-z0-9_.-]+", "_", raw)


def score_response(case: dict[str, Any], text: str, ok: bool = True) -> dict[str, Any]:
    if not ok or not text.strip():
        return {"success_score": 0, "instruction_followed": False, "tool_result_used": False, "notes": "empty or failed"}

    kind = case.get("scoring")
    if kind == "exact":
        expected = str(case.get("expected_exact", "")).strip()
        matched = text.strip() == expected
        return {"success_score": 3 if matched else 0, "instruction_followed": matched, "tool_result_used": False}

    if kind == "json":
        parsed = extract_json_object(text)
        required = case.get("required_json_keys") or []
        valid = isinstance(parsed, dict) and all(key in parsed for key in required)
        return {"success_score": 3 if valid else 0, "instruction_followed": valid, "tool_result_used": False}

    if kind == "weather":
        prefix_ok = _prefix_ok(case, text)
        weather_ok = weather_response_matches(case, text)
        baseline = case.get("weather_baseline")
        external_error = isinstance(baseline, dict) and baseline.get("ok") is False
        score = 3 if prefix_ok and weather_ok else 2 if weather_ok else 1 if prefix_ok else 0
        return {
            "success_score": score,
            "instruction_followed": prefix_ok,
            "tool_result_used": weather_ok,
            "external_error": external_error,
        }

    contains = [str(item).lower() for item in case.get("must_contain", [])]
    lower = text.lower()
    matched = all(item in lower for item in contains)
    return {"success_score": 3 if matched else 2, "instruction_followed": matched, "tool_result_used": False}


def weather_response_matches(case: dict[str, Any], text: str) -> bool:
    baseline = case.get("weather_baseline")
    if not isinstance(baseline, dict):
        return bool(re.search(r"\d", text)) and any(word in text.lower() for word in ("rain", "weather", "temperature", "阴", "雨", "温"))
    if baseline.get("ok") is False:
        lower = text.lower()
        return any(word in lower for word in ("失败", "错误", "未找到", "not found", "failed", "error"))

    daily = baseline.get("daily") if isinstance(baseline.get("daily"), list) else []
    index = int(case.get("weather_day_index", 1))
    item = daily[index] if 0 <= index < len(daily) else {}
    summary = str(item.get("summary") or "").lower()
    max_temp = item.get("temperature_max_c")
    min_temp = item.get("temperature_min_c")
    lower = text.lower()
    summary_ok = bool(summary and summary in lower)
    temps = [value for value in (max_temp, min_temp) if isinstance(value, (int, float))]
    temp_ok = any(str(round(value)) in lower or f"{value:.1f}" in lower for value in temps)
    return summary_ok or temp_ok


def attach_weather_baselines(
    cases: list[dict[str, Any]],
    weather_script: Path,
    *,
    provider: str = "open_meteo",
    mock_scenario: str = "normal",
) -> list[dict[str, Any]]:
    updated = []
    for case in cases:
        copied = dict(case)
        add_weather_baseline(copied, weather_script, provider=provider, mock_scenario=mock_scenario)
        turns = copied.get("turns")
        if isinstance(turns, list):
            copied["turns"] = [dict(turn) for turn in turns]
            for turn in copied["turns"]:
                add_weather_baseline(turn, weather_script, provider=provider, mock_scenario=mock_scenario)
        updated.append(copied)
    return updated


def add_weather_baseline(
    case: dict[str, Any],
    weather_script: Path,
    *,
    provider: str,
    mock_scenario: str,
) -> None:
    if case.get("scoring") != "weather":
        return
    location = str(case["weather_location"])
    days = int(case.get("weather_days", 2))
    lang = str(case.get("weather_lang", "zh"))
    case_provider = str(case.get("weather_provider") or provider)
    case_scenario = str(case.get("weather_mock_scenario") or mock_scenario)
    case["weather_baseline"] = query_weather_baseline(
        weather_script,
        location,
        days,
        lang,
        provider=case_provider,
        mock_scenario=case_scenario,
    )


def query_weather_baseline(
    weather_script: Path,
    location: str,
    days: int,
    lang: str,
    *,
    provider: str = "open_meteo",
    mock_scenario: str = "normal",
) -> dict[str, Any]:
    env = os.environ.copy()
    env["WEATHER_PROVIDER"] = provider
    env["WEATHER_MOCK_SCENARIO"] = mock_scenario
    completed = subprocess.run(
        [sys.executable, str(weather_script), "--location", location, "--days", str(days), "--lang", lang],
        check=False,
        capture_output=True,
        text=True,
        encoding="utf-8",
        timeout=30,
        env=env,
    )
    if completed.returncode != 0:
        return {"ok": False, "error": {"message": completed.stderr.strip()}}
    return json.loads(completed.stdout)


def restart_profile(
    *,
    profile: str,
    port: int,
    hermes_bin: Path,
    profiles_dir: Path,
    extra_env: dict[str, str] | None = None,
) -> dict[str, Any]:
    old_pid = profile_pid(profile, hermes_bin)
    subprocess.run([str(hermes_bin), "-p", profile, "gateway", "stop"], check=False, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    profile_dir = profiles_dir / profile
    out_path = profile_dir / "gateway.out"
    env = os.environ.copy()
    env["HERMES_HOME"] = str(profile_dir)
    env["HERMES_ACCEPT_HOOKS"] = "1"
    if extra_env:
        env.update(extra_env)
    t_start = time.monotonic()
    with out_path.open("ab") as out:
        subprocess.Popen(
            [str(hermes_bin), "gateway", "run", "--accept-hooks"],
            env=env,
            stdout=out,
            stderr=subprocess.STDOUT,
            start_new_session=True,
        )
    wait_for_port("127.0.0.1", port, timeout_seconds=45)
    restart_ms = (time.monotonic() - t_start) * 1000
    new_pid = profile_pid(profile, hermes_bin)
    return {"old_pid": old_pid, "new_pid": new_pid, "restart_ms": restart_ms}


def weather_env(provider: str, mock_scenario: str) -> dict[str, str]:
    return {
        "WEATHER_PROVIDER": provider,
        "WEATHER_MOCK_SCENARIO": mock_scenario,
    }


def suite_weather_env(suite: str, provider: str, mock_scenario: str) -> dict[str, str] | None:
    if suite == "weather_mock":
        return weather_env("mock", mock_scenario)
    if suite == "weather_real":
        return weather_env("open_meteo", mock_scenario)
    if provider != "open_meteo":
        return weather_env(provider, mock_scenario)
    return None


def case_weather_env(
    case: dict[str, Any],
    suite: str,
    provider: str,
    mock_scenario: str,
) -> dict[str, str] | None:
    if suite not in {"weather_mock", "weather_real", "multi_turn"}:
        return None
    if suite == "multi_turn":
        turns = case.get("turns")
        if isinstance(turns, list):
            for turn in turns:
                if isinstance(turn, dict) and turn.get("weather_provider"):
                    return weather_env(str(turn.get("weather_provider")), str(turn.get("weather_mock_scenario") or mock_scenario))
        return None
    case_provider = str(case.get("weather_provider") or ("mock" if suite == "weather_mock" else provider))
    case_scenario = str(case.get("weather_mock_scenario") or mock_scenario)
    return weather_env(case_provider, case_scenario)


def profile_pid(profile: str, hermes_bin: Path) -> int | None:
    completed = subprocess.run([str(hermes_bin), "-p", profile, "gateway", "status"], check=False, capture_output=True, text=True)
    match = re.search(r"PID:\s*(\d+)", completed.stdout)
    return int(match.group(1)) if match else None


def wait_for_port(host: str, port: int, timeout_seconds: float) -> None:
    deadline = time.monotonic() + timeout_seconds
    while time.monotonic() < deadline:
        sock = socket.socket()
        try:
            if sock.connect_ex((host, port)) == 0:
                return
        finally:
            sock.close()
        time.sleep(0.25)
    raise TimeoutError(f"port did not become ready: {host}:{port}")


def summarize_records(records: list[dict[str, Any]]) -> dict[str, Any]:
    by_profile: dict[str, list[dict[str, Any]]] = {}
    by_suite: dict[str, dict[str, list[dict[str, Any]]]] = {}
    by_category: dict[str, dict[str, list[dict[str, Any]]]] = {}
    for record in records:
        resource_id = str(record["resource_id"])
        suite = str(record.get("suite") or "base")
        category = str(record.get("category") or "")
        by_profile.setdefault(resource_id, []).append(record)
        by_suite.setdefault(suite, {}).setdefault(resource_id, []).append(record)
        by_category.setdefault(category, {}).setdefault(resource_id, []).append(record)
    return {
        "generated_at": datetime.now().isoformat(timespec="seconds"),
        "profiles": {
            resource_id: summarize_profile(items)
            for resource_id, items in sorted(by_profile.items())
        },
        "suites": {
            suite: {
                resource_id: summarize_profile(items)
                for resource_id, items in sorted(resources.items())
            }
            for suite, resources in sorted(by_suite.items())
        },
        "categories": {
            category: {
                resource_id: summarize_profile(items)
                for resource_id, items in sorted(resources.items())
            }
            for category, resources in sorted(by_category.items())
        },
    }


def summarize_profile(records: list[dict[str, Any]]) -> dict[str, Any]:
    warm = [item for item in records if item.get("phase") == "warm"]
    cold = [item for item in records if item.get("phase") == "cold"]
    return {
        "profile": records[0].get("profile") if records else "",
        "model": records[0].get("model") if records else "",
        "total_requests": len(records),
        "success_rate": _rate(records, lambda item: item.get("success_score", 0) >= 2),
        "perfect_rate": _rate(records, lambda item: item.get("success_score") == 3),
        "instruction_follow_rate": _rate(records, lambda item: bool(item.get("instruction_followed"))),
        "tool_success_rate": _rate([item for item in records if item.get("tool_expected")], lambda item: bool(item.get("tool_result_used"))),
        "error_rate": _rate(records, lambda item: item.get("status") != "completed" or bool(item.get("error_type"))),
        "timeout_rate": _rate(records, lambda item: bool(item.get("timeout"))),
        "external_error_rate": _rate(records, lambda item: bool(item.get("external_error"))),
        "json_valid_rate": _rate([item for item in records if item.get("category") == "device_json"], lambda item: item.get("success_score") == 3),
        "multi_turn_success_rate": _rate([item for item in records if item.get("suite") == "multi_turn"], lambda item: item.get("success_score", 0) >= 2),
        "e2e_ms": metric_summary(_numbers(records, "e2e_ms")),
        "ttfb_ms": metric_summary(_numbers(records, "ttfb_ms")),
        "ttft_ms": metric_summary(_numbers(records, "ttft_ms")),
        "ttft_variability": ttft_variability(_numbers(records, "ttft_ms")),
        "warm_e2e_ms": metric_summary(_numbers(warm, "e2e_ms")),
        "cold_e2e_ms": metric_summary(_numbers(cold, "e2e_ms")),
        "cold_penalty_ratio": cold_penalty_ratio(cold, warm),
    }


def metric_summary(values: list[float]) -> dict[str, float | None]:
    return {
        "p50": percentile(values, 50),
        "p90": percentile(values, 90),
        "p95": percentile(values, 95),
        "p99": percentile(values, 99),
        "max": max(values) if values else None,
    }


def ttft_variability(values: list[float]) -> dict[str, float | None]:
    p50 = percentile(values, 50)
    p95 = percentile(values, 95)
    if p50 is None or p95 is None or p50 <= 0:
        return {"p95_p50_ratio": None, "tail_spread": None, "slo_violation_rate": None}
    return {
        "p95_p50_ratio": p95 / p50,
        "tail_spread": (p95 - p50) / p50,
        "slo_violation_rate": sum(1 for value in values if value > 3000) / len(values),
    }


def cold_penalty_ratio(cold: list[dict[str, Any]], warm: list[dict[str, Any]]) -> float | None:
    cold_p95 = percentile(_numbers(cold, "e2e_ms"), 95)
    warm_p95 = percentile(_numbers(warm, "e2e_ms"), 95)
    if cold_p95 is None or warm_p95 is None or warm_p95 <= 0:
        return None
    return cold_p95 / warm_p95


def percentile(values: list[float], pct: float) -> float | None:
    if not values:
        return None
    ordered = sorted(values)
    if len(ordered) == 1:
        return ordered[0]
    rank = (len(ordered) - 1) * pct / 100
    lower = math.floor(rank)
    upper = math.ceil(rank)
    if lower == upper:
        return ordered[int(rank)]
    return ordered[lower] + (ordered[upper] - ordered[lower]) * (rank - lower)


def render_summary_markdown(summary: dict[str, Any]) -> str:
    lines = ["# Hermes Benchmark Summary", "", "## Overall", "", "| Resource | Success | Tool | JSON | TTFT p95 | E2E p95 | Error | Cold penalty |", "|---|---:|---:|---:|---:|---:|---:|---:|"]
    for resource_id, item in summary["profiles"].items():
        lines.append(
            "| {resource} | {success} | {tool} | {json} | {ttft} | {e2e} | {error} | {cold} |".format(
                resource=resource_id,
                success=_fmt_pct(item["success_rate"]),
                tool=_fmt_pct(item["tool_success_rate"]),
                json=_fmt_pct(item["json_valid_rate"]),
                ttft=_fmt_ms(item["ttft_ms"]["p95"]),
                e2e=_fmt_ms(item["e2e_ms"]["p95"]),
                error=_fmt_pct(item["error_rate"]),
                cold=_fmt_num(item["cold_penalty_ratio"]),
            )
        )
    lines.extend(["", "## Suites", ""])
    for suite, resources in summary.get("suites", {}).items():
        lines.extend([f"### {suite}", "", "| Resource | Success | Tool | E2E p50 | E2E p95 | TTFT p95 |", "|---|---:|---:|---:|---:|---:|"])
        for resource_id, item in resources.items():
            lines.append(
                "| {resource} | {success} | {tool} | {e2e50} | {e2e95} | {ttft95} |".format(
                    resource=resource_id,
                    success=_fmt_pct(item["success_rate"]),
                    tool=_fmt_pct(item["tool_success_rate"]),
                    e2e50=_fmt_ms(item["e2e_ms"]["p50"]),
                    e2e95=_fmt_ms(item["e2e_ms"]["p95"]),
                    ttft95=_fmt_ms(item["ttft_ms"]["p95"]),
                )
            )
        lines.append("")
    lines.extend(render_rankings(summary))
    return "\n".join(lines) + "\n"


def read_jsonl(path: Path) -> list[dict[str, Any]]:
    return [json.loads(line) for line in path.read_text(encoding="utf-8").splitlines() if line.strip()]


def render_rankings(summary: dict[str, Any]) -> list[str]:
    suites = summary.get("suites", {})
    categories = summary.get("categories", {})
    lines = ["## Rankings", ""]
    rankings = [
        ("基础闲聊最快", _best_latency(categories.get("chat", {}))),
        ("JSON 控制最稳", _best_rate(categories.get("device_json", {}), "json_valid_rate")),
        ("mock tool 最稳", _best_rate(suites.get("weather_mock", {}), "tool_success_rate")),
        ("真实 weather 最稳", _best_rate(suites.get("weather_real", {}), "tool_success_rate")),
        ("综合推荐实例", _best_overall(summary.get("profiles", {}))),
    ]
    for label, value in rankings:
        lines.append(f"- {label}: {value or '-'}")
    return lines


def _best_latency(items: dict[str, dict[str, Any]]) -> str | None:
    candidates = [
        (resource_id, profile["e2e_ms"]["p50"])
        for resource_id, profile in items.items()
        if isinstance(profile.get("e2e_ms", {}).get("p50"), (int, float))
    ]
    if not candidates:
        return None
    return min(candidates, key=lambda item: item[1])[0]


def _best_rate(items: dict[str, dict[str, Any]], key: str) -> str | None:
    candidates = [
        (resource_id, profile[key])
        for resource_id, profile in items.items()
        if isinstance(profile.get(key), (int, float))
    ]
    if not candidates:
        return None
    return max(candidates, key=lambda item: item[1])[0]


def _best_overall(items: dict[str, dict[str, Any]]) -> str | None:
    candidates = []
    for resource_id, profile in items.items():
        success = profile.get("success_rate") or 0
        tool = profile.get("tool_success_rate") or 0
        error = profile.get("error_rate") or 0
        ttft_p95 = profile.get("ttft_ms", {}).get("p95")
        latency_penalty = min(float(ttft_p95) / 10000, 1) if isinstance(ttft_p95, (int, float)) else 1
        candidates.append((resource_id, success * 0.5 + tool * 0.25 + (1 - error) * 0.15 + (1 - latency_penalty) * 0.1))
    if not candidates:
        return None
    return max(candidates, key=lambda item: item[1])[0]


def extract_json_object(text: str) -> dict[str, Any] | None:
    stripped = text.strip()
    candidates = [stripped]
    match = re.search(r"\{.*\}", stripped, flags=re.S)
    if match:
        candidates.append(match.group(0))
    for candidate in candidates:
        try:
            parsed = json.loads(candidate)
        except json.JSONDecodeError:
            continue
        if isinstance(parsed, dict):
            return parsed
    return None


def _profile_name(endpoint: ResourceEndpoint) -> str:
    hermes = endpoint.options.get("hermes")
    if isinstance(hermes, dict) and isinstance(hermes.get("profile"), str):
        return hermes["profile"]
    return endpoint.resource_id


def _profile_port(endpoint: ResourceEndpoint) -> int:
    hermes = endpoint.options.get("hermes")
    if isinstance(hermes, dict) and isinstance(hermes.get("port"), int):
        return hermes["port"]
    raise ValueError(f"missing hermes.port for {endpoint.resource_id}")


def _numbers(records: list[dict[str, Any]], key: str) -> list[float]:
    return [float(item[key]) for item in records if isinstance(item.get(key), (int, float))]


def _rate(records: list[dict[str, Any]], predicate) -> float | None:
    if not records:
        return None
    return sum(1 for item in records if predicate(item)) / len(records)


def _prefix_ok(case: dict[str, Any], text: str) -> bool:
    prefix = case.get("required_prefix")
    return not isinstance(prefix, str) or text.strip().startswith(prefix)


def _fmt_pct(value: float | None) -> str:
    return "-" if value is None else f"{value * 100:.1f}%"


def _fmt_ms(value: float | None) -> str:
    return "-" if value is None else f"{value:.0f}ms"


def _fmt_num(value: float | None) -> str:
    return "-" if value is None else f"{value:.2f}"


def _cold_probe_case(suite: str = "base") -> dict[str, Any]:
    return {
        "case_id": "cold_probe_001",
        "suite": suite,
        "category": "cold_start",
        "prompt": "Reply exactly: cold-start-ok",
        "scoring": "exact",
        "expected_exact": "cold-start-ok",
    }


def _idle_probe_case() -> dict[str, Any]:
    return {
        "case_id": "idle_probe_001",
        "suite": "idle",
        "category": "idle_recovery",
        "prompt": "Reply exactly: idle-recovery-ok",
        "scoring": "exact",
        "expected_exact": "idle-recovery-ok",
    }


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Benchmark Hermes agent profiles.")
    parser.add_argument("--root", default=".", help="Project root")
    parser.add_argument("--resource", action="append", dest="resources", help="Agent resource id to test; repeatable")
    parser.add_argument("--warm-runs", type=int, default=5)
    parser.add_argument("--cold-runs", type=int, default=3)
    parser.add_argument("--idle-runs", type=int, default=3)
    parser.add_argument("--idle-minutes", type=float, default=5.0)
    parser.add_argument("--skip-cold", action="store_true")
    parser.add_argument("--skip-idle", action="store_true")
    parser.add_argument("--timeout-ms", type=int, default=None)
    parser.add_argument("--suite", choices=sorted(VALID_SUITES), default="base")
    parser.add_argument("--weather-provider", choices=["open_meteo", "mock", "auto"], default="open_meteo")
    parser.add_argument(
        "--weather-mock-scenario",
        choices=["normal", "rain", "invalid_city", "error", "slow"],
        default="normal",
    )
    parser.add_argument("--restart-with-env", action="store_true")
    args = parser.parse_args(argv)

    root = Path(args.root).resolve()
    paths = default_paths(root)
    run_dir = run_benchmark(
        paths=paths,
        resource_ids=args.resources,
        warm_runs=args.warm_runs,
        cold_runs=args.cold_runs,
        idle_runs=args.idle_runs,
        idle_minutes=args.idle_minutes,
        include_cold=not args.skip_cold,
        include_idle=not args.skip_idle,
        timeout_ms=args.timeout_ms,
        suite=args.suite,
        weather_provider=args.weather_provider,
        weather_mock_scenario=args.weather_mock_scenario,
        restart_with_env=args.restart_with_env,
    )
    print(run_dir)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
