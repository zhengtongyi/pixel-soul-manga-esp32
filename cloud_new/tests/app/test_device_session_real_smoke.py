from __future__ import annotations

import asyncio
import json
import os
import unittest
import wave
from dataclasses import asdict
from pathlib import Path
from typing import Callable

from cloud_new.app import DeviceAudioConfig, DeviceAudioStreamConfig, DeviceSession
from cloud_new.clients.asr_client import AsrAudioMetadata, AsrRequest, AsrResult
from cloud_new.clients.agent_client import create_agent_client_from_config_file, load_agent_client_config
from cloud_new.clients.asr_client import create_asr_client_from_config_file, load_asr_client_config
from cloud_new.clients.tts_client import create_tts_client_from_config_file, load_tts_client_config
from cloud_new.pipeline import VoicePipeline, VoicePipelineConfig
from cloud_new.pipeline.types import derive_agent_session_key
from cloud_new.tests.recording import ScenarioRecorder, now_ms, pcm_bytes_to_wav_bytes


REAL_SMOKE_ENV = "PIXEL_SOUL_SESSION_REAL_SMOKE"
MAIN_WAV_ENV = "PIXEL_SOUL_ASR_SMOKE_WAV"
CONTROL_WAV_ENV = "PIXEL_SOUL_SESSION_CONTROL_WAV"
RESOURCE_WAV_DIR = Path(__file__).resolve().parents[1] / "wav"
PRE_AGENT_ROUTER_CASES_PATH = RESOURCE_WAV_DIR / "pre_agent_router_cases.json"
REAL_SESSION_ID = "sess_real_smoke"
REAL_TURN_ID = "turn_real_smoke"


def _real_smoke_enabled() -> bool:
    return os.environ.get(REAL_SMOKE_ENV) == "1"


class DeviceSessionRealSmokeTests(unittest.IsolatedAsyncioTestCase):
    async def asyncSetUp(self) -> None:
        if not _real_smoke_enabled():
            self.skipTest(f"set {REAL_SMOKE_ENV}=1 to run real app device session smoke")

    async def test_real_audio_turn_runs_asr_agent_tts_and_sends_pcm_chunk(self) -> None:
        await self._run_real_audio_turn_case()

    async def test_real_cold_wake_greeting_sends_wake_chunk(self) -> None:
        await self._run_real_wake_case()

    async def test_real_control_audio_short_circuits_agent_tts(self) -> None:
        await self._run_real_control_case()

    async def test_real_pre_agent_router_control_variants(self) -> None:
        await self._run_real_pre_agent_router_control_variants()

    async def test_real_interrupt_during_audio_turn_records_cleanup(self) -> None:
        await self._run_real_cancel_during_audio_turn(kind="interrupt")

    async def test_real_disconnect_during_audio_turn_records_cleanup(self) -> None:
        await self._run_real_cancel_during_audio_turn(kind="disconnect")

    async def _run_real_audio_turn_case(self) -> None:
        recorder = ScenarioRecorder("app_device_session_real_audio_turn")
        bundle = await RealSessionBundle.create(require_asr=True)
        running: asyncio.Task[None] | None = None
        error: BaseException | None = None
        session_id: str | None = None
        agent_session_key: str | None = None
        audio_path = audio_path_from_env(MAIN_WAV_ENV)
        started_at_ms = now_ms()

        recorder.record_input(
            {
                "scenario": "audio_turn",
                "audio_path": str(audio_path),
                "trace_id": "real-audio-1",
            }
        )

        try:
            recorder.event("case", "case_started")
            running = asyncio.create_task(bundle.session.run(connect_payload(trace_id="real-connect")))
            await wait_until(lambda: bundle.transport.has_json_type("connect_ack"))
            bundle.transport.push_json(hello_payload(cold_start_warmup=False, trace_id="real-start"))
            await wait_until(lambda: bundle.session.snapshot().active_session_id is not None)
            bundle.transport.push_json(audio_metadata_from_env(MAIN_WAV_ENV, trace_id="real-audio-1"))
            bundle.transport.push_binary(audio_bytes_from_env(MAIN_WAV_ENV))
            await wait_until(
                lambda: bool(bundle.transport.audio_chunk_jsons()) or bool(bundle.transport.error_codes()),
                timeout_s=120.0,
            )
            await wait_until(
                lambda: bundle.session.snapshot().current_turn_id is None or bool(bundle.transport.error_codes()),
                timeout_s=30.0,
            )

            chunks = bundle.transport.audio_chunk_jsons()
            self.assertEqual(bundle.transport.error_codes(), [])
            self.assertGreaterEqual(len(chunks), 1)
            self.assertTrue(bundle.transport.binary)
            self.assertTrue(all(chunk["audio_format"] == "pcm_s16le" for chunk in chunks))
            self.assertTrue(all(chunk["sample_rate"] == bundle.session.audio_config.output.sample_rate for chunk in chunks))
            self.assertTrue(all(chunk["kind"] == "reply" for chunk in chunks))
            session_id = bundle.session.snapshot().active_session_id
            self.assertIsNotNone(session_id)
            agent_session_key = derive_agent_session_key(bundle.session.device_id, session_id or "")

            asr_request = AsrRequest(metadata=_asr_metadata_from_path(audio_path), audio_path=str(audio_path), trace_id="real-asr-record")
            asr_result = await bundle.asr_client.transcribe(asr_request)
            reply_text = "".join(chunk.get("text", "") for chunk in chunks)
            pcm_bytes = b"".join(bundle.transport.binary)
            first_chunk = chunks[0]
            wav_bytes = pcm_bytes_to_wav_bytes(
                pcm_bytes=pcm_bytes,
                sample_rate=int(first_chunk["sample_rate"]),
                channels=int(first_chunk["channels"]),
                bits_per_sample=int(first_chunk["bits_per_sample"]),
            )

            recorder.write_artifact_text("asr_transcript.txt", asr_result.transcript)
            recorder.write_artifact_json("asr_result.json", asdict(asr_result))
            recorder.write_artifact_text("agent_reply.txt", reply_text)
            recorder.write_artifact_bytes("output.pcm", pcm_bytes)
            recorder.write_artifact_bytes("tts.wav", wav_bytes)
            recorder.write_artifact_text("downlink.jsonl", _jsonl_lines(bundle.transport.json))
            export = recorder.export_hermes_session(agent_session_key)
            recorder.record_output(
                {
                    "session_id": session_id,
                    "agent_session_key": agent_session_key,
                    "asr_transcript": asr_result.transcript,
                    "reply_text": reply_text,
                    "audio_chunk_count": len(chunks),
                    "export_path": export["output_path"],
                }
            )
            recorder.record_real_call(
                {
                    "scenario": "audio_turn",
                    "session_id": session_id,
                    "agent_session_key": agent_session_key,
                    "trace_id": "real-audio-1",
                    "asr_transcript": asr_result.transcript,
                    "reply_text": reply_text,
                    "audio_chunk_count": len(chunks),
                    "pcm_bytes": len(pcm_bytes),
                    "hermes_export_path": export["output_path"],
                }
            )
            recorder.record_timing(
                {
                    "case_id": "case",
                    "scenario": "audio_turn",
                    "latency_ms": now_ms() - started_at_ms,
                    "asr_latency_ms": asr_result.timing.latency_ms,
                    "audio_chunk_count": len(chunks),
                }
            )
            recorder.write_case(
                "case",
                {
                    "case_id": "case",
                    "suite": "app/device_session",
                    "scenario": "audio_turn",
                    "result": "passed",
                    "session_id": session_id,
                    "agent_session_key": agent_session_key,
                    "input": {
                        "audio_path": str(audio_path),
                        "audio_metadata": audio_metadata_from_env(MAIN_WAV_ENV, trace_id="real-audio-1"),
                    },
                    "assertions": [
                        {"name": "audio_chunk_emitted", "result": "passed"},
                        {"name": "reply_chunk_kind_is_reply", "result": "passed"},
                        {"name": "audio_format_is_pcm_s16le", "result": "passed"},
                        {"name": "asr_transcript_recorded", "result": "passed"},
                        {"name": "hermes_export_recorded", "result": "passed"},
                    ],
                    "artifacts": {
                        "asr_transcript.txt": "artifacts/asr_transcript.txt",
                        "asr_result.json": "artifacts/asr_result.json",
                        "agent_reply.txt": "artifacts/agent_reply.txt",
                        "tts.wav": "artifacts/tts.wav",
                        "output.pcm": "artifacts/output.pcm",
                        "downlink.jsonl": "artifacts/downlink.jsonl",
                        "hermes_session_export.jsonl": "artifacts/hermes_session_export.jsonl",
                        "hermes_session_export.meta.json": "artifacts/hermes_session_export.meta.json",
                    },
                    "errors": [],
                },
            )
            recorder.event("case", "case_finished", result="passed")
        except BaseException as exc:
            error = exc
            recorder.event("case", "case_failed", error=type(exc).__name__, message=str(exc))
        finally:
            await bundle.close(running)
            recorder.finalize(
                result="passed" if error is None else "failed",
                report_lines=[
                    "# app_device_session_real_audio_turn",
                    "",
                    "## 输入",
                    f"- audio_path: {audio_path}",
                    "- scenario: audio_turn",
                    "- trace_id: real-audio-1",
                    "",
                    "## 经过",
                    "- connect -> hello -> audio metadata + binary",
                    "- ASR 真实识别",
                    "- Agent 真实导出会话",
                    "- TTS 真实生成 PCM",
                    "",
                    "## 产物",
                    "- asr_transcript.txt",
                    "- asr_result.json",
                    "- agent_reply.txt",
                    "- tts.wav",
                    "- output.pcm",
                    "- downlink.jsonl",
                    "- hermes_session_export.jsonl",
                    "",
                    "## 结论",
                    f"- {'passed' if error is None else 'failed'}",
                ],
                summary_extra={
                    "session_id": session_id,
                    "agent_session_key": agent_session_key,
                    "scenario": "audio_turn",
                },
            )
        if error is not None:
            raise error

    async def _run_real_wake_case(self) -> None:
        recorder = ScenarioRecorder("app_device_session_real_wake")
        bundle = await RealSessionBundle.create(require_asr=False)
        running: asyncio.Task[None] | None = None
        error: BaseException | None = None
        session_id: str | None = None
        agent_session_key: str | None = None
        started_at_ms = now_ms()

        recorder.record_input({"scenario": "wake_greeting", "trace_id": "real-wake"})

        try:
            recorder.event("case", "case_started")
            running = asyncio.create_task(bundle.session.run(connect_payload(trace_id="real-connect")))
            await wait_until(lambda: bundle.transport.has_json_type("connect_ack"))
            bundle.transport.push_json(hello_payload(cold_start_warmup=True, trace_id="real-wake"))
            await wait_until(
                lambda: bool(bundle.transport.audio_chunk_jsons()) or bool(bundle.transport.error_codes()),
                timeout_s=120.0,
            )

            chunks = bundle.transport.audio_chunk_jsons()
            self.assertEqual(bundle.transport.error_codes(), [])
            self.assertGreaterEqual(len(chunks), 1)
            self.assertTrue(all(chunk["kind"] == "wake_greeting" for chunk in chunks))
            session_id = bundle.session.snapshot().active_session_id
            self.assertIsNotNone(session_id)
            agent_session_key = derive_agent_session_key(bundle.session.device_id, session_id or "")
            reply_text = "".join(chunk.get("text", "") for chunk in chunks)
            pcm_bytes = b"".join(bundle.transport.binary)
            first_chunk = chunks[0]
            wav_bytes = pcm_bytes_to_wav_bytes(
                pcm_bytes=pcm_bytes,
                sample_rate=int(first_chunk["sample_rate"]),
                channels=int(first_chunk["channels"]),
                bits_per_sample=int(first_chunk["bits_per_sample"]),
            )

            recorder.write_artifact_text("agent_reply.txt", reply_text)
            recorder.write_artifact_bytes("output.pcm", pcm_bytes)
            recorder.write_artifact_bytes("tts.wav", wav_bytes)
            recorder.write_artifact_text("downlink.jsonl", _jsonl_lines(bundle.transport.json))
            export = recorder.export_hermes_session(agent_session_key)
            recorder.record_output(
                {
                    "session_id": session_id,
                    "agent_session_key": agent_session_key,
                    "reply_text": reply_text,
                    "audio_chunk_count": len(chunks),
                    "export_path": export["output_path"],
                }
            )
            recorder.record_real_call(
                {
                    "scenario": "wake_greeting",
                    "session_id": session_id,
                    "agent_session_key": agent_session_key,
                    "reply_text": reply_text,
                    "audio_chunk_count": len(chunks),
                    "pcm_bytes": len(pcm_bytes),
                    "hermes_export_path": export["output_path"],
                }
            )
            recorder.record_timing(
                {
                    "case_id": "case",
                    "scenario": "wake_greeting",
                    "latency_ms": now_ms() - started_at_ms,
                    "audio_chunk_count": len(chunks),
                }
            )
            recorder.write_case(
                "case",
                {
                    "case_id": "case",
                    "suite": "app/device_session",
                    "scenario": "wake_greeting",
                    "result": "passed",
                    "session_id": session_id,
                    "agent_session_key": agent_session_key,
                    "assertions": [
                        {"name": "wake_chunk_emitted", "result": "passed"},
                        {"name": "wake_chunk_kind_is_wake_greeting", "result": "passed"},
                        {"name": "hermes_export_recorded", "result": "passed"},
                    ],
                    "artifacts": {
                        "agent_reply.txt": "artifacts/agent_reply.txt",
                        "tts.wav": "artifacts/tts.wav",
                        "output.pcm": "artifacts/output.pcm",
                        "downlink.jsonl": "artifacts/downlink.jsonl",
                        "hermes_session_export.jsonl": "artifacts/hermes_session_export.jsonl",
                        "hermes_session_export.meta.json": "artifacts/hermes_session_export.meta.json",
                    },
                    "errors": [],
                },
            )
            recorder.event("case", "case_finished", result="passed")
        except BaseException as exc:
            error = exc
            recorder.event("case", "case_failed", error=type(exc).__name__, message=str(exc))
        finally:
            await bundle.close(running)
            recorder.finalize(
                result="passed" if error is None else "failed",
                report_lines=[
                    "# app_device_session_real_wake",
                    "",
                    "## 输入",
                    "- scenario: wake_greeting",
                    "- trace_id: real-wake",
                    "",
                    "## 经过",
                    "- connect -> hello(cold_start_warmup=true)",
                    "- VoicePipeline 输出 wake_greeting",
                    "- Hermes session 导出",
                    "",
                    "## 产物",
                    "- agent_reply.txt",
                    "- tts.wav",
                    "- output.pcm",
                    "- downlink.jsonl",
                    "- hermes_session_export.jsonl",
                    "",
                    "## 结论",
                    f"- {'passed' if error is None else 'failed'}",
                ],
                summary_extra={
                    "session_id": session_id,
                    "agent_session_key": agent_session_key,
                    "scenario": "wake_greeting",
                },
            )
        if error is not None:
            raise error

    async def _run_real_control_case(self) -> None:
        recorder = ScenarioRecorder("app_device_session_real_control")
        running: asyncio.Task[None] | None = None
        error: BaseException | None = None
        started_at_ms = now_ms()
        control_audio_path = audio_path_from_env(
            CONTROL_WAV_ENV,
            default_path=RESOURCE_WAV_DIR / "audio_control1.wav",
        )
        bundle = await RealSessionBundle.create(
            require_asr=True,
            audio_config=audio_config_from_path(control_audio_path),
        )

        recorder.record_input(
            {
                "scenario": "control_only",
                "audio_path": str(control_audio_path),
                "trace_id": "real-control",
            }
        )

        try:
            recorder.event("case", "case_started")
            running = asyncio.create_task(bundle.session.run(connect_payload(trace_id="real-connect")))
            await wait_until(lambda: bundle.transport.has_json_type("connect_ack"))
            bundle.transport.push_json(hello_payload(cold_start_warmup=False, trace_id="real-start"))
            await wait_until(lambda: bundle.session.snapshot().active_session_id is not None)
            bundle.transport.push_json(audio_metadata_from_path(control_audio_path, trace_id="real-control"))
            bundle.transport.push_binary(audio_bytes_from_path(control_audio_path))
            await wait_until(
                lambda: any(payload.get("event") == "device_control" for payload in bundle.transport.json)
                or bool(bundle.transport.error_codes()),
                timeout_s=120.0,
            )

            controls = [payload for payload in bundle.transport.json if payload.get("event") == "device_control"]
            self.assertEqual(bundle.transport.error_codes(), [])
            self.assertEqual(len(controls), 1)
            self.assertEqual(bundle.transport.audio_chunk_jsons(), [])
            self.assertIn(controls[0]["data"]["intent_type"], {"stop", "device_action", "empty"})
            self.assertIsNone(bundle.session.snapshot().current_turn_id)

            asr_request = AsrRequest(
                metadata=_asr_metadata_from_path(control_audio_path),
                audio_path=str(control_audio_path),
                trace_id="real-control-asr-record",
            )
            asr_result = await bundle.asr_client.transcribe(asr_request)
            recorder.write_artifact_text("asr_transcript.txt", asr_result.transcript)
            recorder.write_artifact_json("asr_result.json", asdict(asr_result))
            recorder.write_artifact_text("downlink.jsonl", _jsonl_lines(bundle.transport.json))
            recorder.record_output(
                {
                    "agent_called": False,
                    "device_control": controls[0],
                    "asr_transcript": asr_result.transcript,
                }
            )
            recorder.record_real_call(
                {
                    "scenario": "control_only",
                    "trace_id": "real-control",
                    "asr_transcript": asr_result.transcript,
                    "device_control": controls[0],
                    "agent_called": False,
                }
            )
            recorder.record_timing(
                {
                    "case_id": "case",
                    "scenario": "control_only",
                    "latency_ms": now_ms() - started_at_ms,
                    "asr_latency_ms": asr_result.timing.latency_ms,
                }
            )
            recorder.write_case(
                "case",
                {
                    "case_id": "case",
                    "suite": "app/device_session",
                    "scenario": "control_only",
                    "result": "passed",
                    "assertions": [
                        {"name": "control_event_emitted", "result": "passed"},
                        {"name": "no_audio_chunk_emitted", "result": "passed"},
                        {"name": "agent_not_called", "result": "passed"},
                    ],
                    "artifacts": {
                        "asr_transcript.txt": "artifacts/asr_transcript.txt",
                        "asr_result.json": "artifacts/asr_result.json",
                        "downlink.jsonl": "artifacts/downlink.jsonl",
                    },
                    "errors": [],
                },
            )
            recorder.event("case", "case_finished", result="passed")
        except BaseException as exc:
            error = exc
            recorder.event("case", "case_failed", error=type(exc).__name__, message=str(exc))
        finally:
            await bundle.close(running)
            recorder.finalize(
                result="passed" if error is None else "failed",
                report_lines=[
                    "# app_device_session_real_control",
                    "",
                    "## 输入",
                    f"- audio_path: {control_audio_path}",
                    "- scenario: control_only",
                    "- trace_id: real-control",
                    "",
                    "## 经过",
                    "- connect -> hello -> audio metadata + binary",
                    "- ASR 真实识别后短路为 device_control",
                    "- 不调用 Agent / TTS",
                    "",
                    "## 产物",
                    "- asr_transcript.txt",
                    "- asr_result.json",
                    "- downlink.jsonl",
                    "",
                    "## 结论",
                    f"- {'passed' if error is None else 'failed'}",
                ],
                summary_extra={
                    "scenario": "control_only",
                },
            )
        if error is not None:
            raise error

    async def _run_real_pre_agent_router_control_variants(self) -> None:
        cases = _load_pre_agent_router_cases()
        if not cases:
            self.skipTest(f"missing pre-agent-router control cases at {PRE_AGENT_ROUTER_CASES_PATH}")

        for case in cases:
            scenario_id = f"app_device_session_real_{Path(case['filename']).stem}"
            await self._run_real_control_variant(
                scenario_id=scenario_id,
                audio_path=RESOURCE_WAV_DIR / str(case["filename"]),
                expected_text=str(case["text"]),
                expected_intent=str(case["intent_type"]),
                should_call_agent=bool(case["should_call_agent"]),
                expected_device_action_hint=case.get("device_action_hint"),
                expected_reason=case.get("reason"),
                expected_agent_hint=case.get("agent_hint"),
            )

    async def _run_real_control_variant(
        self,
        *,
        scenario_id: str,
        audio_path: Path,
        expected_text: str,
        expected_intent: str,
        should_call_agent: bool,
        expected_device_action_hint: object | None,
        expected_reason: object | None,
        expected_agent_hint: object | None,
    ) -> None:
        recorder = ScenarioRecorder(scenario_id)
        bundle = await RealSessionBundle.create(
            require_asr=True,
            audio_config=audio_config_from_path(audio_path),
        )
        running: asyncio.Task[None] | None = None
        error: BaseException | None = None
        started_at_ms = now_ms()

        recorder.record_input(
            {
                "scenario": "pre_agent_router_control_variant",
                "audio_path": str(audio_path),
                "expected_text": expected_text,
                "expected_intent": expected_intent,
            }
        )

        try:
            recorder.event("case", "case_started")
            running = asyncio.create_task(bundle.session.run(connect_payload(trace_id="real-connect")))
            await wait_until(lambda: bundle.transport.has_json_type("connect_ack"))
            bundle.transport.push_json(hello_payload(cold_start_warmup=False, trace_id="real-start"))
            await wait_until(lambda: bundle.session.snapshot().active_session_id is not None)
            bundle.transport.push_json(audio_metadata_from_path(audio_path, trace_id="real-control"))
            bundle.transport.push_binary(audio_bytes_from_path(audio_path))
            await wait_until(
                lambda: any(payload.get("event") == "device_control" for payload in bundle.transport.json)
                or bool(bundle.transport.error_codes())
                or bool(bundle.transport.audio_chunk_jsons()),
                timeout_s=120.0,
            )

            asr_request = AsrRequest(
                metadata=_asr_metadata_from_path(audio_path),
                audio_path=str(audio_path),
                trace_id="real-control-asr-record",
            )
            asr_result = await bundle.asr_client.transcribe(asr_request)
            self.assertTrue(
                _same_text_ignoring_terminal_punctuation(asr_result.transcript, expected_text),
                f"ASR transcript mismatch: actual={asr_result.transcript!r}, expected={expected_text!r}",
            )

            if should_call_agent:
                self.assertGreaterEqual(len(bundle.transport.audio_chunk_jsons()), 1)
                self.assertTrue(bundle.transport.binary)
                self.assertEqual(bundle.transport.error_codes(), [])
                export_path = _write_control_variant_artifacts(recorder, bundle, asr_result, scenario_id)
                recorder.record_output(
                    {
                        "agent_called": True,
                        "asr_transcript": asr_result.transcript,
                        "export_path": export_path,
                    }
                )
            else:
                controls = [payload for payload in bundle.transport.json if payload.get("event") == "device_control"]
                self.assertEqual(bundle.transport.audio_chunk_jsons(), [])
                self.assertEqual(bundle.transport.error_codes(), [])
                self.assertEqual(len(controls), 1)
                self.assertEqual(controls[0]["data"]["intent_type"], expected_intent)
                if expected_device_action_hint is not None:
                    self.assertEqual(controls[0]["data"]["device_action_hint"], expected_device_action_hint)
                if expected_reason is not None:
                    self.assertEqual(controls[0]["data"]["reason"], expected_reason)
                recorder.write_artifact_text("asr_transcript.txt", asr_result.transcript)
                recorder.write_artifact_json("asr_result.json", asdict(asr_result))
                recorder.write_artifact_text("downlink.jsonl", _jsonl_lines(bundle.transport.json))
                recorder.record_output(
                    {
                        "agent_called": False,
                        "device_control": controls[0],
                        "asr_transcript": asr_result.transcript,
                    }
                )

            recorder.record_real_call(
                {
                    "scenario": "pre_agent_router_control_variant",
                    "scenario_id": scenario_id,
                    "audio_path": str(audio_path),
                    "asr_transcript": asr_result.transcript,
                    "intent_type": expected_intent,
                    "agent_called": should_call_agent,
                    "agent_hint": expected_agent_hint,
                }
            )
            recorder.record_timing(
                {
                    "case_id": "case",
                    "scenario": "pre_agent_router_control_variant",
                    "latency_ms": now_ms() - started_at_ms,
                    "asr_latency_ms": asr_result.timing.latency_ms,
                }
            )
            recorder.write_case(
                "case",
                {
                    "case_id": "case",
                    "suite": "app/device_session",
                    "scenario": "pre_agent_router_control_variant",
                    "result": "passed",
                    "assertions": [
                        {"name": "asr_transcript_matches", "result": "passed"},
                        {"name": "pre_agent_router_route_matches", "result": "passed"},
                        {"name": "record_written", "result": "passed"},
                    ],
                    "artifacts": {
                        "asr_transcript.txt": "artifacts/asr_transcript.txt",
                        "asr_result.json": "artifacts/asr_result.json",
                        "downlink.jsonl": "artifacts/downlink.jsonl",
                    },
                    "errors": [],
                },
            )
            recorder.event("case", "case_finished", result="passed")
        except BaseException as exc:
            error = exc
            recorder.event("case", "case_failed", error=type(exc).__name__, message=str(exc))
        finally:
            await bundle.close(running)
            recorder.finalize(
                result="passed" if error is None else "failed",
                report_lines=[
                    f"# {scenario_id}",
                    "",
                    "## 输入",
                    f"- audio_path: {audio_path}",
                    f"- expected_text: {expected_text}",
                    f"- expected_intent: {expected_intent}",
                    "",
                    "## 经过",
                    "- connect -> hello -> audio metadata + binary",
                    "- ASR 真实识别",
                    "- pre_agent_router 路由校验",
                    "",
                    "## 产物",
                    "- asr_transcript.txt",
                    "- asr_result.json",
                    "- downlink.jsonl",
                    "",
                    "## 结论",
                    f"- {'passed' if error is None else 'failed'}",
                ],
                summary_extra={
                    "scenario": "pre_agent_router_control_variant",
                    "audio_path": str(audio_path),
                    "expected_text": expected_text,
                    "expected_intent": expected_intent,
                },
            )
        if error is not None:
            raise error

    async def _run_real_cancel_during_audio_turn(self, *, kind: str) -> None:
        scenario_id = f"app_device_session_real_{kind}_during_turn"
        recorder = ScenarioRecorder(scenario_id)
        audio_path = audio_path_from_env(MAIN_WAV_ENV, default_path=RESOURCE_WAV_DIR / "audio_t2.pcm")
        audio_config = audio_config_from_path(audio_path)
        bundle = await RealSessionBundle.create(require_asr=True, audio_config=audio_config)
        running: asyncio.Task[None] | None = None
        error: BaseException | None = None
        session_id: str | None = None
        turn_id: str | None = None
        started_at_ms = now_ms()

        recorder.record_input(
            {
                "scenario": scenario_id,
                "audio_path": str(audio_path),
                "cancel_kind": kind,
            }
        )

        try:
            recorder.event("case", "case_started")
            running = asyncio.create_task(bundle.session.run(connect_payload(trace_id="real-connect", audio_config=audio_config)))
            await wait_until(lambda: bundle.transport.has_json_type("connect_ack"))
            bundle.transport.push_json(hello_payload(cold_start_warmup=False, trace_id="real-start"))
            await wait_until(lambda: bundle.session.snapshot().active_session_id is not None)
            session_id = bundle.session.snapshot().active_session_id

            bundle.transport.push_json(audio_metadata_from_path(audio_path, trace_id=f"real-{kind}"))
            bundle.transport.push_binary(audio_bytes_from_path(audio_path))
            await wait_until(lambda: bundle.session.snapshot().current_turn_id is not None, timeout_s=5.0)
            turn_id = bundle.session.snapshot().current_turn_id

            if kind == "interrupt":
                bundle.transport.push_json({"type": "end", "trace_id": "real-end"})
            else:
                await bundle.transport.close()

            await asyncio.wait_for(running, timeout=120.0)
            self.assertIsNone(bundle.session.snapshot().active_session_id)
            self.assertIsNone(bundle.session.snapshot().current_turn_id)

            recorder.write_artifact_text("downlink.jsonl", _jsonl_lines(bundle.transport.json))
            recorder.record_output(
                {
                    "session_id": session_id,
                    "turn_id": turn_id,
                    "cancel_kind": kind,
                    "audio_chunk_count": len(bundle.transport.audio_chunk_jsons()),
                    "error_codes": bundle.transport.error_codes(),
                }
            )
            recorder.record_real_call(
                {
                    "scenario": scenario_id,
                    "session_id": session_id,
                    "turn_id": turn_id,
                    "cancel_kind": kind,
                    "provider_path": "DeviceSession -> VoicePipeline -> ASR started, then cancelled",
                }
            )
            recorder.record_timing({"case_id": "case", "scenario": scenario_id, "latency_ms": now_ms() - started_at_ms})
            recorder.write_case(
                "case",
                {
                    "case_id": "case",
                    "suite": "app/device_session",
                    "scenario": scenario_id,
                    "result": "passed",
                    "session_id": session_id,
                    "turn_id": turn_id,
                    "assertions": [
                        {"name": "turn_started", "result": "passed"},
                        {"name": "session_cleaned", "result": "passed"},
                        {"name": "current_turn_cleared", "result": "passed"},
                    ],
                    "artifacts": {"downlink.jsonl": "artifacts/downlink.jsonl"},
                    "errors": [],
                },
            )
            recorder.event("case", "case_finished", result="passed")
        except BaseException as exc:
            error = exc
            recorder.event("case", "case_failed", error=type(exc).__name__, message=str(exc))
        finally:
            await bundle.close(running if running is not None and not running.done() else None)
            recorder.finalize(
                result="passed" if error is None else "failed",
                report_lines=[
                    f"# {scenario_id}",
                    "",
                    "## 输入",
                    f"- audio_path: {audio_path}",
                    f"- cancel_kind: {kind}",
                    "",
                    "## 经过",
                    "- connect -> hello -> audio metadata + binary",
                    "- turn 入队并开始真实 VoicePipeline 处理",
                    f"- {'设备发送 end 中断' if kind == 'interrupt' else '设备 WebSocket 断连'}",
                    "- DeviceSession 清理 active session 和 current turn",
                    "",
                    "## 产物",
                    "- downlink.jsonl",
                    "",
                    "## 结论",
                    f"- {'passed' if error is None else 'failed'}",
                ],
                summary_extra={
                    "scenario": scenario_id,
                    "session_id": session_id,
                    "turn_id": turn_id,
                    "cancel_kind": kind,
                },
            )
        if error is not None:
            raise error


class RealSessionBundle:
    def __init__(
        self,
        *,
        session: DeviceSession,
        transport: RecordingTransport,
        asr_client: object,
        agent_client: object,
        tts_client: object,
    ) -> None:
        self.session = session
        self.transport = transport
        self.asr_client = asr_client
        self.agent_client = agent_client
        self.tts_client = tts_client
        self._clients = [asr_client, agent_client, tts_client]

    @classmethod
    async def create(cls, *, require_asr: bool, audio_config: DeviceAudioConfig | None = None) -> RealSessionBundle:
        _require_real_configs(require_asr=require_asr)
        asr_client = create_asr_client_from_config_file() if require_asr else UnusedAsrClient()
        agent_client = create_agent_client_from_config_file()
        tts_client = create_tts_client_from_config_file()
        bound_audio_config = audio_config or audio_config_from_env(require_asr=require_asr)
        pipeline = VoicePipeline(
            asr_client=asr_client,
            agent_client=agent_client,
            tts_client=tts_client,
            config=VoicePipelineConfig(
                target_audio_format=bound_audio_config.output.format,
                target_sample_rate=bound_audio_config.output.sample_rate,
                target_channels=bound_audio_config.output.channels,
            ),
        )
        transport = RecordingTransport()
        session = DeviceSession(
            device_id="real-smoke-device",
            pipeline=pipeline,
            transport=transport,
            audio_config=bound_audio_config,
        )
        return cls(
            session=session,
            transport=transport,
            asr_client=asr_client,
            agent_client=agent_client,
            tts_client=tts_client,
        )

    async def close(self, running: asyncio.Task[None] | None = None) -> None:
        await self.session.close()
        if running is not None:
            await running
        for client in self._clients:
            close = getattr(client, "close", None)
            if close is None:
                continue
            result = close()
            if hasattr(result, "__await__"):
                await result


class RecordingTransport:
    def __init__(self) -> None:
        self.json: list[dict[str, object]] = []
        self.binary: list[bytes] = []
        self._json_in: asyncio.Queue[dict[str, object] | None] = asyncio.Queue()
        self._binary_in: asyncio.Queue[bytes | None] = asyncio.Queue()

    def push_json(self, payload: dict[str, object]) -> None:
        self._json_in.put_nowait(payload)

    def push_binary(self, payload: bytes) -> None:
        self._binary_in.put_nowait(payload)

    async def recv_json(self, timeout_s: float | None = None) -> dict[str, object]:
        if timeout_s is None:
            payload = await self._json_in.get()
        else:
            payload = await asyncio.wait_for(self._json_in.get(), timeout=timeout_s)
        if payload is None:
            raise EOFError("websocket closed")
        return payload

    async def recv_binary(self) -> bytes:
        payload = await self._binary_in.get()
        if payload is None:
            raise EOFError("websocket closed")
        return payload

    async def send_json(self, payload: dict[str, object]) -> None:
        self.json.append(payload)

    async def send_binary(self, payload: bytes) -> None:
        self.binary.append(payload)

    async def close(self) -> None:
        self._json_in.put_nowait(None)
        self._binary_in.put_nowait(None)

    def audio_chunk_jsons(self) -> list[dict[str, object]]:
        return [payload for payload in self.json if payload.get("type") == "audio_chunk"]

    def error_codes(self) -> list[object]:
        return [payload["code"] for payload in self.json if payload.get("type") == "error"]

    def has_json_type(self, message_type: str) -> bool:
        return any(payload.get("type") == message_type for payload in self.json)


class UnusedAsrClient:
    async def transcribe(self, request: object) -> object:
        raise AssertionError("ASR should not be called in this wake-only smoke")


def _require_real_configs(*, require_asr: bool) -> None:
    asr_config = load_asr_client_config() if require_asr else None
    agent_config = load_agent_client_config()
    tts_config = load_tts_client_config()
    if asr_config is not None and asr_config.provider.strip().lower() in {"mock", "mock_asr", "mock-asr"}:
        raise unittest.SkipTest("ASR config must use a real provider")
    if agent_config.provider.strip().lower() in {"mock", "mock_agent", "mock-agent"}:
        raise unittest.SkipTest("Agent config must use a real provider")
    if tts_config.provider.strip().lower() in {"mock", "mock_tts", "mock-tts"}:
        raise unittest.SkipTest("TTS config must use a real provider")


def audio_bytes_from_env(env_name: str) -> bytes:
    return audio_bytes_from_path(audio_path_from_env(env_name))


def audio_bytes_from_path(path: Path) -> bytes:
    return path.read_bytes()


def hello_payload(*, session_id: str = REAL_SESSION_ID, cold_start_warmup: bool = False, trace_id: str = "trace") -> dict[str, object]:
    return {
        "type": "hello",
        "session_id": session_id,
        "cold_start_warmup": cold_start_warmup,
        "trace_id": trace_id,
    }


def audio_metadata_from_env(env_name: str, *, trace_id: str) -> dict[str, object]:
    return audio_metadata_from_path(audio_path_from_env(env_name), trace_id=trace_id)


def audio_metadata_from_path(path: Path, *, trace_id: str, session_id: str = REAL_SESSION_ID, turn_id: str = REAL_TURN_ID) -> dict[str, object]:
    if path.suffix.lower() == ".pcm":
        sample_rate = int(os.environ.get("PIXEL_SOUL_SESSION_PCM_SAMPLE_RATE", "24000"))
        channels = int(os.environ.get("PIXEL_SOUL_SESSION_PCM_CHANNELS", "1"))
        bits_per_sample = int(os.environ.get("PIXEL_SOUL_SESSION_PCM_BITS", "16"))
        duration_ms = int(path.stat().st_size * 8 * 1000 / sample_rate / channels / bits_per_sample)
        return {
            "type": "audio",
            "session_id": session_id,
            "turn_id": turn_id,
            "trace_id": trace_id,
            "audio_format": "pcm_s16le",
            "sample_rate": sample_rate,
            "channels": channels,
            "bits_per_sample": bits_per_sample,
            "actual_bytes": path.stat().st_size,
            "duration_ms": duration_ms,
        }
    with wave.open(str(path), "rb") as wav:
        frames = wav.getnframes()
        sample_rate = wav.getframerate()
        duration_ms = int(frames * 1000 / sample_rate) if sample_rate else None
        return {
            "type": "audio",
            "session_id": session_id,
            "turn_id": turn_id,
            "trace_id": trace_id,
            "audio_format": "wav",
            "sample_rate": sample_rate,
            "channels": wav.getnchannels(),
            "bits_per_sample": wav.getsampwidth() * 8,
            "actual_bytes": path.stat().st_size,
            "duration_ms": duration_ms,
        }


def audio_config_from_env(*, require_asr: bool) -> DeviceAudioConfig:
    if not require_asr:
        return DeviceAudioConfig()
    return audio_config_from_path(audio_path_from_env(MAIN_WAV_ENV))


def audio_config_from_path(path: Path) -> DeviceAudioConfig:
    output = DeviceAudioStreamConfig(
        format="pcm_s16le",
        sample_rate=int(os.environ.get("PIXEL_SOUL_SESSION_OUTPUT_SAMPLE_RATE", "16000")),
        channels=1,
        bits_per_sample=16,
    )
    if path.suffix.lower() == ".pcm":
        return DeviceAudioConfig(
            input=DeviceAudioStreamConfig(
                format="pcm_s16le",
                sample_rate=int(os.environ.get("PIXEL_SOUL_SESSION_PCM_SAMPLE_RATE", "24000")),
                channels=int(os.environ.get("PIXEL_SOUL_SESSION_PCM_CHANNELS", "1")),
                bits_per_sample=int(os.environ.get("PIXEL_SOUL_SESSION_PCM_BITS", "16")),
            ),
            output=output,
        )
    with wave.open(str(path), "rb") as wav:
        return DeviceAudioConfig(
            input=DeviceAudioStreamConfig(
                format="wav",
                sample_rate=wav.getframerate(),
                channels=wav.getnchannels(),
                bits_per_sample=wav.getsampwidth() * 8,
            ),
            output=output,
        )


def connect_payload(*, trace_id: str, audio_config: DeviceAudioConfig | None = None) -> dict[str, object]:
    config = audio_config or audio_config_from_env(require_asr=bool(os.environ.get(MAIN_WAV_ENV)))
    return {
        "type": "connect",
        "device_id": "real-smoke-device",
        "trace_id": trace_id,
        "input_audio_config": _stream_config_json(config.input),
        "output_audio_config": _stream_config_json(config.output),
    }


def _stream_config_json(config: DeviceAudioStreamConfig) -> dict[str, object]:
    return {
        "format": config.format,
        "sample_rate": config.sample_rate,
        "channels": config.channels,
        "bits_per_sample": config.bits_per_sample,
    }


def audio_path_from_env(env_name: str, *, default_path: Path | None = None) -> Path:
    raw_path = os.environ.get(env_name)
    if not raw_path:
        if default_path is not None and default_path.is_file():
            return default_path
        raise unittest.SkipTest(f"{env_name} is required for real session smoke")
    path = Path(raw_path)
    if not path.is_file():
        raise AssertionError(f"smoke audio not found: {path}")
    return path


def _load_pre_agent_router_cases() -> list[dict[str, object]]:
    if not PRE_AGENT_ROUTER_CASES_PATH.is_file():
        return []
    payload = json.loads(PRE_AGENT_ROUTER_CASES_PATH.read_text(encoding="utf-8"))
    if not isinstance(payload, dict):
        raise AssertionError(f"invalid control case manifest: {PRE_AGENT_ROUTER_CASES_PATH}")
    cases: list[dict[str, object]] = []
    for filename, case in payload.items():
        if not isinstance(case, dict):
            raise AssertionError(f"invalid control case entry for {filename}")
        entry = {"filename": filename}
        entry.update(case)
        cases.append(entry)
    return cases


def _same_text_ignoring_terminal_punctuation(actual: str, expected: str) -> bool:
    punctuation = "。！？!?；;，,、."
    return actual.strip().strip(punctuation).strip() == expected.strip().strip(punctuation).strip()


def _write_control_variant_artifacts(
    recorder: ScenarioRecorder,
    bundle: "RealSessionBundle",
    asr_result: AsrResult,
    scenario_id: str,
) -> str:
    chunks = bundle.transport.audio_chunk_jsons()
    reply_text = "".join(str(chunk.get("text", "")) for chunk in chunks)
    pcm_bytes = b"".join(bundle.transport.binary)
    first_chunk = chunks[0]
    wav_bytes = pcm_bytes_to_wav_bytes(
        pcm_bytes=pcm_bytes,
        sample_rate=int(first_chunk["sample_rate"]),
        channels=int(first_chunk["channels"]),
        bits_per_sample=int(first_chunk["bits_per_sample"]),
    )
    recorder.write_artifact_text("asr_transcript.txt", asr_result.transcript)
    recorder.write_artifact_json("asr_result.json", asdict(asr_result))
    recorder.write_artifact_text("agent_reply.txt", reply_text)
    recorder.write_artifact_bytes("output.pcm", pcm_bytes)
    recorder.write_artifact_bytes("tts.wav", wav_bytes)
    recorder.write_artifact_text("downlink.jsonl", _jsonl_lines(bundle.transport.json))
    session_id = bundle.session.snapshot().active_session_id
    agent_session_key = derive_agent_session_key(bundle.session.device_id, session_id or "")
    export = recorder.export_hermes_session(agent_session_key)
    return str(export["output_path"])


def _jsonl_lines(payloads: list[dict[str, object]]) -> str:
    return "\n".join(json.dumps(payload, ensure_ascii=False) for payload in payloads) + "\n"


def _asr_metadata_from_path(path: Path) -> AsrAudioMetadata:
    if path.suffix.lower() == ".pcm":
        sample_rate = int(os.environ.get("PIXEL_SOUL_SESSION_PCM_SAMPLE_RATE", "24000"))
        channels = int(os.environ.get("PIXEL_SOUL_SESSION_PCM_CHANNELS", "1"))
        bits_per_sample = int(os.environ.get("PIXEL_SOUL_SESSION_PCM_BITS", "16"))
        duration_ms = int(path.stat().st_size * 8 * 1000 / sample_rate / channels / bits_per_sample)
        return AsrAudioMetadata(
            audio_format="pcm_s16le",
            sample_rate=sample_rate,
            channels=channels,
            bits_per_sample=bits_per_sample,
            duration_ms=duration_ms,
            bytes_len=path.stat().st_size,
        )
    with wave.open(str(path), "rb") as wav:
        frames = wav.getnframes()
        sample_rate = wav.getframerate()
        duration_ms = int(frames * 1000 / sample_rate) if sample_rate else None
        return AsrAudioMetadata(
            audio_format="wav",
            sample_rate=sample_rate,
            channels=wav.getnchannels(),
            bits_per_sample=wav.getsampwidth() * 8,
            duration_ms=duration_ms,
            bytes_len=path.stat().st_size,
        )


async def wait_until(predicate: Callable[[], bool], *, timeout_s: float = 1.0) -> None:
    import asyncio

    loop = asyncio.get_running_loop()
    deadline = loop.time() + timeout_s
    while loop.time() < deadline:
        if predicate():
            return
        await asyncio.sleep(0.05)
    raise AssertionError("condition was not reached before timeout")


if __name__ == "__main__":
    unittest.main()
