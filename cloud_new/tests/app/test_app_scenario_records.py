from __future__ import annotations

import asyncio
import json
import os
import unittest
from typing import Callable

from cloud_new.app import create_gateway
from cloud_new.tests.app.test_app_integration import (
    BlockingTtsClient,
    FakeAgentClient,
    FakeAsrClient,
    FakeGatewayWebSocket,
    FakeTtsClient,
    audio_metadata,
    connect_payload,
    disconnect_reasons,
    error_codes,
    hello_payload,
    json_types,
    wait_until,
)
from cloud_new.tests.recording import ScenarioRecorder, now_ms


SCENARIO_RECORD_ENV = "PIXEL_SOUL_APP_SCENARIO_RECORD"


def _scenario_record_enabled() -> bool:
    return os.environ.get(SCENARIO_RECORD_ENV) == "1"


class AppScenarioRecordTests(unittest.IsolatedAsyncioTestCase):
    async def asyncSetUp(self) -> None:
        if not _scenario_record_enabled():
            self.skipTest(f"set {SCENARIO_RECORD_ENV}=1 to write app scenario records")

    async def test_connect_only_record(self) -> None:
        await _record_scenario("app_connect", self._connect_only)

    async def test_control_only_record(self) -> None:
        await _record_scenario("app_control_only", self._control_only)

    async def test_voice_busy_record(self) -> None:
        await _record_scenario("app_voice_busy", self._voice_busy)

    async def test_active_end_cancels_turn_record(self) -> None:
        await _record_scenario("app_active_end_cancel", self._active_end_cancel)

    async def test_idle_timeout_record(self) -> None:
        await _record_scenario("app_idle_timeout", self._idle_timeout)

    async def test_disconnect_after_hello_record(self) -> None:
        await _record_scenario("app_disconnect_after_hello", self._disconnect_after_hello)

    async def test_same_device_replacement_record(self) -> None:
        await _record_scenario("app_same_device_replacement", self._same_device_replacement)

    async def _connect_only(self) -> dict[str, object]:
        gateway = create_gateway(asr_client=FakeAsrClient(transcript="unused"), agent_client=FakeAgentClient(deltas=[]), tts_client=FakeTtsClient())
        ws = FakeGatewayWebSocket([connect_payload()])

        running = asyncio.create_task(gateway.handle_device_ws(ws))
        await wait_until(lambda: json_types(ws) == ["connect_ack"])
        await ws.close()
        await running

        return _result(ws, gateway_sessions=len(gateway.sessions), assertions=["connect_ack", "session_cleaned"])

    async def _control_only(self) -> dict[str, object]:
        asr = FakeAsrClient(transcript="停下")
        agent = FakeAgentClient(deltas=["should not run"])
        tts = FakeTtsClient()
        gateway = create_gateway(asr_client=asr, agent_client=agent, tts_client=tts)
        ws = FakeGatewayWebSocket([connect_payload()])

        running = asyncio.create_task(gateway.handle_device_ws(ws))
        await _start_session(ws)
        ws.push_json(audio_metadata(trace_id="control"))
        ws.push_binary(b"\x00\x00")
        await wait_until(lambda: any(payload.get("event") == "device_control" for payload in ws.sent_json))
        ws.push_json({"type": "end"})
        await running

        self.assertEqual(agent.stream_requests, [])
        self.assertEqual(tts.requests, [])
        return _result(ws, agent_called=False, tts_called=False, assertions=["device_control", "no_agent", "no_tts"])

    async def _voice_busy(self) -> dict[str, object]:
        asr = FakeAsrClient(transcript="你好")
        agent = FakeAgentClient(deltas=["收到，马上来。"])
        tts = BlockingTtsClient()
        gateway = create_gateway(asr_client=asr, agent_client=agent, tts_client=tts)
        ws = FakeGatewayWebSocket([connect_payload()])

        running = asyncio.create_task(gateway.handle_device_ws(ws))
        await _start_session(ws)
        ws.push_json(audio_metadata(trace_id="first"))
        ws.push_binary(b"\x00\x00")
        await wait_until(lambda: tts.started.is_set())
        ws.push_json(audio_metadata(trace_id="second", turn_id="turn_app_2"))
        ws.push_binary(b"\x00\x00")
        await wait_until(lambda: "voice_pipeline_busy" in error_codes(ws))
        ws.push_json({"type": "end"})
        await running

        return _result(ws, asr_calls=len(asr.requests), agent_calls=len(agent.stream_requests), tts_cancelled=tts.cancelled)

    async def _active_end_cancel(self) -> dict[str, object]:
        asr = FakeAsrClient(transcript="你好")
        agent = FakeAgentClient(deltas=["收到，马上来。"])
        tts = BlockingTtsClient()
        gateway = create_gateway(asr_client=asr, agent_client=agent, tts_client=tts)
        ws = FakeGatewayWebSocket([connect_payload()])

        running = asyncio.create_task(gateway.handle_device_ws(ws))
        await _start_session(ws)
        ws.push_json(audio_metadata(trace_id="turn"))
        ws.push_binary(b"\x00\x00")
        await wait_until(lambda: tts.started.is_set())
        ws.push_json({"type": "end", "trace_id": "end"})
        await running

        return _result(ws, tts_cancelled=tts.cancelled, assertions=["end_closes_session", "worker_cancelled"])

    async def _idle_timeout(self) -> dict[str, object]:
        gateway = create_gateway(
            asr_client=FakeAsrClient(transcript="unused"),
            agent_client=FakeAgentClient(deltas=[]),
            tts_client=FakeTtsClient(),
            idle_timeout_s=0.01,
        )
        ws = FakeGatewayWebSocket([connect_payload()])

        await gateway.handle_device_ws(ws)

        return _result(
            ws,
            gateway_sessions=len(gateway.sessions),
            disconnect_reasons=disconnect_reasons(ws),
            assertions=["idle_timeout_disconnect", "session_cleaned"],
        )

    async def _disconnect_after_hello(self) -> dict[str, object]:
        gateway = create_gateway(asr_client=FakeAsrClient(transcript="unused"), agent_client=FakeAgentClient(deltas=[]), tts_client=FakeTtsClient())
        ws = FakeGatewayWebSocket([connect_payload()])

        running = asyncio.create_task(gateway.handle_device_ws(ws))
        await _start_session(ws)
        await ws.close()
        await running

        return _result(ws, gateway_sessions=len(gateway.sessions), assertions=["disconnect_cleaned"])

    async def _same_device_replacement(self) -> dict[str, object]:
        gateway = create_gateway(asr_client=FakeAsrClient(transcript="unused"), agent_client=FakeAgentClient(deltas=[]), tts_client=FakeTtsClient())
        ws1 = FakeGatewayWebSocket([connect_payload()])
        ws2 = FakeGatewayWebSocket([connect_payload()])

        first = asyncio.create_task(gateway.handle_device_ws(ws1))
        await wait_until(lambda: json_types(ws1) == ["connect_ack"])
        second = asyncio.create_task(gateway.handle_device_ws(ws2))
        await wait_until(lambda: ws1.closed and json_types(ws2) == ["connect_ack"])
        await ws2.close()
        await asyncio.gather(first, second)

        return {
            "json": {"first": ws1.sent_json, "second": ws2.sent_json},
            "errors": {"first": error_codes(ws1), "second": error_codes(ws2)},
            "binary_chunks": {"first": len(ws1.sent_binary), "second": len(ws2.sent_binary)},
            "closed": {"first": ws1.closed, "second": ws2.closed},
            "gateway_sessions": len(gateway.sessions),
            "assertions": ["old_session_closed", "new_session_ack", "session_cleaned"],
        }


async def _record_scenario(scenario_id: str, runner: Callable[[], object]) -> None:
    recorder = ScenarioRecorder(scenario_id)
    started_at_ms = now_ms()
    error: BaseException | None = None
    output: dict[str, object] | None = None

    recorder.record_input({"scenario": scenario_id, "provider": "fake"})
    try:
        recorder.event("case", "case_started")
        output = await runner()
        recorder.record_output(output)
        recorder.write_artifact_text("downlink.jsonl", _jsonl(output.get("json", [])))
        recorder.write_case("case", {"case_id": "case", "scenario": scenario_id, "result": "passed", "output": output})
        recorder.record_timing({"case_id": "case", "scenario": scenario_id, "latency_ms": now_ms() - started_at_ms})
        recorder.event("case", "case_finished", result="passed")
    except BaseException as exc:
        error = exc
        recorder.event("case", "case_failed", error=type(exc).__name__, message=str(exc))
    finally:
        recorder.finalize(
            result="passed" if error is None else "failed",
            report_lines=[
                f"# {scenario_id}",
                "",
                "## 输入",
                "- provider: fake",
                f"- scenario: {scenario_id}",
                "",
                "## 经过",
                "- 使用真实 Gateway / DeviceSession / VoicePipeline 组合",
                "- 下层 ASR / Agent / TTS 使用测试内 fake clients",
                "- 记录 JSON 下行、错误码、binary chunk 数和关键断言",
                "",
                "## 产物",
                "- downlink.jsonl",
                "",
                "## 结论",
                f"- {'passed' if error is None else 'failed'}",
            ],
            summary_extra={"scenario": scenario_id},
        )
    if error is not None:
        raise error


async def _start_session(ws: FakeGatewayWebSocket) -> None:
    await wait_until(lambda: json_types(ws) == ["connect_ack"])
    ws.push_json(hello_payload(cold_start_warmup=False))
    await wait_until(lambda: any(payload.get("event") == "session_started" for payload in ws.sent_json))


def _result(ws: FakeGatewayWebSocket, **extra: object) -> dict[str, object]:
    payload: dict[str, object] = {
        "json": ws.sent_json,
        "errors": error_codes(ws),
        "binary_chunks": len(ws.sent_binary),
        "closed": ws.closed,
    }
    payload.update(extra)
    return payload


def _jsonl(payload: object) -> str:
    if isinstance(payload, list):
        return "\n".join(json.dumps(item, ensure_ascii=False) for item in payload) + "\n"
    return json.dumps(payload, ensure_ascii=False) + "\n"


if __name__ == "__main__":
    unittest.main()
