from __future__ import annotations

import asyncio
import json
import os
import unittest
from dataclasses import asdict

from cloud_new.clients.agent_client import (
    AgentRequest,
    AgentRequestMetadata,
    create_agent_client_from_config_file,
    load_agent_client_config,
)
from cloud_new.tests.recording import ScenarioRecorder, now_ms


REAL_SMOKE_ENV = "PIXEL_SOUL_AGENT_REAL_SMOKE"


class AgentClientRealSmokeTests(unittest.TestCase):
    def setUp(self) -> None:
        if os.environ.get(REAL_SMOKE_ENV) != "1":
            self.skipTest(f"set {REAL_SMOKE_ENV}=1 to run real Agent smoke")

    def test_real_agent_run_returns_non_empty_reply(self) -> None:
        self._run_case(case_id="run", use_stream=False)

    def test_real_agent_stream_returns_delta_and_done(self) -> None:
        self._run_case(case_id="stream", use_stream=True)

    def _run_case(self, *, case_id: str, use_stream: bool) -> None:
        config = load_agent_client_config()
        if config.provider.strip().lower() in {"mock", "mock_agent", "mock-agent"}:
            self.skipTest("Agent config must use a real provider")
        if use_stream and config.streaming is False:
            self.skipTest("Agent config streaming is disabled")

        scenario_id = f"agent_client_real_{case_id}"
        recorder = ScenarioRecorder(scenario_id)
        session_id = f"{scenario_id}-{now_ms()}"
        trace_id = f"{session_id}-trace"
        request = real_request(session_id=session_id, trace_id=trace_id)
        client = create_agent_client_from_config_file()
        error: BaseException | None = None

        recorder.record_input(
            {
                "provider": config.provider,
                "streaming": use_stream,
                "request": asdict(request),
            }
        )

        try:
            recorder.event(case_id, "case_started", session_id=session_id)
            if use_stream:
                events = asyncio.run(collect_stream(client.stream(request)))
                stream_records = [asdict(event) for event in events]
                recorder.write_artifact_text(
                    "stream_events.jsonl",
                    "\n".join(json.dumps(record, ensure_ascii=False) for record in stream_records) + "\n",
                )
                self.assertGreater(len(events), 0)
                self.assertEqual(events[-1].event_type, "done")
                reply_text = events[-1].full_text or ""
                provider_info = events[-1].provider_info
                self.assertIsNotNone(provider_info)
                self.assertTrue(reply_text.strip())
                recorder.write_artifact_text("reply.txt", reply_text)
                if provider_info is not None:
                    recorder.write_artifact_json("provider_info.json", asdict(provider_info))
                recorder.record_output(
                    {
                        "reply_text": reply_text,
                        "provider_info": asdict(provider_info) if provider_info is not None else None,
                        "stream_event_count": len(events),
                    }
                )
                recorder.record_real_call(
                    {
                        "case_id": case_id,
                        "mode": "stream",
                        "session_id": session_id,
                        "trace_id": trace_id,
                        "event_count": len(events),
                        "reply_text": reply_text,
                        "provider_info": asdict(provider_info) if provider_info is not None else None,
                    }
                )
                recorder.record_timing(
                    {
                        "case_id": case_id,
                        "mode": "stream",
                        "session_id": session_id,
                        "latency_ms": events[-1].timing.latency_ms if events[-1].timing else None,
                        "provider_latency_ms": (
                            events[-1].timing.provider_latency_ms if events[-1].timing else None
                        ),
                    }
                )
                recorder.write_case(
                    case_id,
                    {
                        "case_id": case_id,
                        "suite": "clients/agent_client",
                        "mode": "stream",
                        "result": "passed",
                        "session_id": session_id,
                        "trace_id": trace_id,
                        "request": asdict(request),
                        "assertions": [
                            {"name": "stream_has_events", "result": "passed"},
                            {"name": "stream_last_event_is_done", "result": "passed"},
                            {"name": "stream_full_text_non_empty", "result": "passed"},
                        ],
                        "artifacts": {
                            "reply.txt": "artifacts/reply.txt",
                            "stream_events.jsonl": "artifacts/stream_events.jsonl",
                            "provider_info.json": "artifacts/provider_info.json",
                        },
                        "errors": [],
                    },
                )
            else:
                result = asyncio.run(client.run(request))
                self.assertTrue(result.reply_text.strip())
                self.assertEqual(result.provider_info.provider, config.provider)
                recorder.write_artifact_text("reply.txt", result.reply_text)
                recorder.write_artifact_json("provider_info.json", asdict(result.provider_info))
                recorder.record_output(
                    {
                        "reply_text": result.reply_text,
                        "provider_info": asdict(result.provider_info),
                    }
                )
                recorder.record_real_call(
                    {
                        "case_id": case_id,
                        "mode": "run",
                        "session_id": session_id,
                        "trace_id": trace_id,
                        "reply_text": result.reply_text,
                        "provider_info": asdict(result.provider_info),
                        "timing": asdict(result.timing),
                    }
                )
                recorder.record_timing(
                    {
                        "case_id": case_id,
                        "mode": "run",
                        "session_id": session_id,
                        "latency_ms": result.timing.latency_ms,
                        "provider_latency_ms": result.timing.provider_latency_ms,
                    }
                )
                recorder.write_case(
                    case_id,
                    {
                        "case_id": case_id,
                        "suite": "clients/agent_client",
                        "mode": "run",
                        "result": "passed",
                        "session_id": session_id,
                        "trace_id": trace_id,
                        "request": asdict(request),
                        "assertions": [
                            {"name": "reply_is_non_empty", "result": "passed"},
                            {"name": "provider_matches_config", "result": "passed"},
                        ],
                        "artifacts": {
                            "reply.txt": "artifacts/reply.txt",
                            "provider_info.json": "artifacts/provider_info.json",
                        },
                        "errors": [],
                    },
                )

            export = recorder.export_hermes_session(session_id)
            recorder.record_output(
                {
                    "hermes_export_path": export["output_path"],
                    "hermes_export_meta_path": export["meta_path"],
                    "hermes_export_record_count": len(export["records"]),
                }
            )
            recorder.event(
                case_id,
                "hermes_export_finished",
                session_id=session_id,
                record_count=len(export["records"]),
            )
            recorder.event(case_id, "case_finished", result="passed")
        except BaseException as exc:
            error = exc
            recorder.event(case_id, "case_failed", error=type(exc).__name__, message=str(exc))
        finally:
            close_result = client.close()
            if hasattr(close_result, "__await__"):
                asyncio.run(close_result)
            recorder.finalize(
                result="passed" if error is None else "failed",
                report_lines=self._report_lines(
                    case_id=case_id,
                    session_id=session_id,
                    trace_id=trace_id,
                    use_stream=use_stream,
                    provider=config.provider,
                ),
                summary_extra={
                    "provider": config.provider,
                    "streaming": use_stream,
                    "session_id": session_id,
                    "trace_id": trace_id,
                },
            )
        if error is not None:
            raise error

    def _report_lines(self, *, case_id: str, session_id: str, trace_id: str, use_stream: bool, provider: str) -> list[str]:
        mode = "stream" if use_stream else "run"
        return [
            f"# agent_client / {case_id}",
            "",
            "## 输入",
            f"- provider: {provider}",
            f"- session_id: {session_id}",
            f"- trace_id: {trace_id}",
            f"- mode: {mode}",
            "",
            "## 经过",
            "- 创建真实 Agent client",
            "- 发起真实 Agent 请求",
            "- 完成 Hermes session export",
            "",
            "## 产物",
            "- reply.txt",
            "- provider_info.json",
            "- hermes_session_export.jsonl",
            "- hermes_session_export.meta.json",
            "",
            "## 结论",
            "- passed",
        ]


def real_request(*, session_id: str, trace_id: str = "agent-real-run") -> AgentRequest:
    return AgentRequest(
        user_text="请用一句中文简短回复：你好。",
        metadata=AgentRequestMetadata(
            device_id="agent-smoke-device",
            session_id=session_id,
            turn_id=f"{session_id}-turn",
            agent_session_key=session_id,
            trace_id=trace_id,
        ),
        timeout_s=120,
    )


async def collect_stream(stream) -> list[object]:
    return [event async for event in stream]


if __name__ == "__main__":
    unittest.main()
