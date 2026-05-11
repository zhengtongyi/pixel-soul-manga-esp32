import asyncio
import json
import sys
import tempfile
import threading
import time
import unittest
import urllib.request
from http.server import ThreadingHTTPServer
from pathlib import Path
from uuid import uuid4

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))

from app.device_api import DeviceAudioApp
from app.server import DeviceRequestHandler
from app.ws_media_gateway import WebSocketMediaGateway
from clients.agent_client.types import AgentRunResult
from clients.asr_client.types import AsrTranscriptionResult
from clients.tts_client.types import TtsSynthesisResult
from common import DeviceRegistry
from session import DeviceEventType, SessionAudioRequest, SessionEventRequest, SessionManager, SessionStartRequest
from session.events import RecordingEventSink
from session.intent_precheck import FEEDBACK_HINTS, STOP_COMMANDS, precheck_intent
from session.sentence_segmenter import consume_complete_sentences


class CloudV04MockCasesTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.recorder = CaseRecorder(ROOT / "tests" / "app_test")

    @classmethod
    def tearDownClass(cls):
        cls.recorder.write_summary()

    def run_case(self, case, func):
        ctx = CaseContext(case)
        started = time.monotonic()
        try:
            func(ctx)
        except Exception as exc:
            ctx.errors.append({"type": type(exc).__name__, "message": str(exc)})
            raise
        finally:
            ctx.duration_ms = int((time.monotonic() - started) * 1000)
            self.recorder.write_case(ctx)

    def test_case_01_device_init_register(self):
        def body(ctx):
            async def run():
                with tempfile.TemporaryDirectory() as tmp:
                    registry = DeviceRegistry(Path(tmp) / "devices.jsonl")
                    gateway = WebSocketMediaGateway(device_registry=registry)
                    conn = FakeWsConnection()
                    await gateway.register("__pending__:1", conn)
                    device_id = await gateway.handle_message("__pending__:1", {
                        "type": "device_init",
                        "request_id": "req_init_001",
                        "device_id": None,
                        "user_id": None,
                        "data": {
                            "firmware": "0.1.0",
                            "model": "pixel-soul-esp32",
                            "chip_id": "chip_test_001",
                            "mac_hash": "mac_hash_001",
                            "nvs_has_device_id": False,
                        },
                    }, conn)
                    ctx.events = conn.events
                    config = conn.first("config_result")
                    state = conn.first("session_state")
                    ctx.assert_true("device_id_generated", device_id.startswith("dev_"))
                    ctx.assert_equal("device_registered", conn.first("device_registered")["device_id"], device_id)
                    ctx.assert_true("registry_exists", registry.latest(device_id) is not None)
                    ctx.assert_equal("audio_format", config["data"]["audio"]["format"], "pcm_s16le")
                    ctx.assert_equal("sample_rate", config["data"]["audio"]["sample_rate"], 16000)
                    ctx.assert_equal("channels", config["data"]["audio"]["channels"], 1)
                    ctx.assert_equal("cloud_state_idle", state["data"]["cloud_state"], "idle")
            asyncio.run(run())
        self.run_case("case_01_device_init_register", body)

    def test_case_02_device_hello_existing(self):
        def body(ctx):
            async def run():
                with tempfile.TemporaryDirectory() as tmp:
                    registry = DeviceRegistry(Path(tmp) / "devices.jsonl")
                    registry.register_or_update(device_id="dev_test_001", client_config={"chip_id": "chip_test_001"})
                    gateway = WebSocketMediaGateway(device_registry=registry)
                    conn = FakeWsConnection()
                    await gateway.register("__pending__:2", conn)
                    device_id = await gateway.handle_message("__pending__:2", {
                        "type": "device_hello",
                        "request_id": "req_hello_001",
                        "device_id": "dev_test_001",
                        "data": {"firmware": "0.1.0", "model": "pixel-soul-esp32", "chip_id": "chip_test_001"},
                    }, conn)
                    ctx.events = conn.events
                    ctx.assert_equal("device_ready_id", conn.first("device_ready")["device_id"], "dev_test_001")
                    ctx.assert_equal("same_device_id", device_id, "dev_test_001")
                    ctx.assert_equal("config_result_sent", conn.first("config_result")["type"], "config_result")
                    ctx.assert_equal("last_seen_record_device", registry.latest("dev_test_001")["device_id"], "dev_test_001")
            asyncio.run(run())
        self.run_case("case_02_device_hello_existing", body)

    def test_case_03_session_start_reuse(self):
        def body(ctx):
            manager = SessionManager(MockAgent(), asr_client=MockAsr(), tts_client=MockTts())
            first = manager.start_session(SessionStartRequest(device_id="dev_test_001"))
            second = manager.start_session(SessionStartRequest(device_id="dev_test_001"))
            ctx.artifacts["responses"] = [first, second]
            ctx.assert_true("first_session_id", bool(first["data"]["session_id"]))
            ctx.assert_equal("reused_session_id", second["data"]["session_id"], first["data"]["session_id"])
            ctx.assert_true("second_reused", second["data"]["reused"])
        self.run_case("case_03_session_start_reuse", body)

    def test_case_04_cold_start_warmup(self):
        def body(ctx):
            async def run():
                agent = MockAgent(run_summary="我在")
                tts = MockTts()
                gateway, manager, registry = make_gateway(agent=agent, tts=tts)
                registry.register_or_update(device_id="dev_warm", client_config={"chip_id": "chip_warm"})
                conn = FakeWsConnection()
                await gateway.register("dev_warm", conn)
                await gateway.handle_message("dev_warm", {
                    "type": "session_start",
                    "request_id": "req_warmup_001",
                    "device_id": "dev_warm",
                    "data": {"reason": "wake_word", "cold_start_warmup": True},
                }, conn)
                ctx.events = conn.events
                ctx.mock_calls = {"agent": agent.calls, "tts": tts.calls}
                ctx.assert_equal("agent_called_once", len(agent.calls), 1)
                ctx.assert_equal("turn_type", agent.calls[0]["metadata"]["turn_type"], "cold_start_warmup")
                ctx.assert_equal("memory_write_disabled", agent.calls[0]["metadata"]["memory_write_allowed"], False)
                ctx.assert_equal("tool_call_disabled", agent.calls[0]["metadata"]["tool_call_allowed"], False)
                ctx.assert_true("tts_short_text", len(tts.calls[0]["text"]) <= 6)
                ctx.assert_equal("wake_greeting", conn.first("wake_greeting")["data"]["text"], "我在")
                ctx.assert_equal("tts_kind", conn.first("tts_chunk_begin")["data"]["kind"], "wake_greeting")
                ctx.assert_equal("final_state_idle", conn.last("session_state")["data"]["cloud_state"], "idle")
            asyncio.run(run())
        self.run_case("case_04_cold_start_warmup", body)

    def test_case_05_normal_pcm_audio_turn(self):
        def body(ctx):
            async def run():
                asr = MockAsr("明天我们去哪玩")
                agent = MockAgent(deltas=["我们可以去公园。", "然后吃点东西。"])
                tts = MockTts()
                gateway, manager, registry = make_gateway(asr=asr, agent=agent, tts=tts)
                registry.register_or_update(device_id="dev_audio", client_config={"chip_id": "chip_audio"})
                conn = FakeWsConnection()
                await gateway.register("dev_audio", conn)
                started = manager.start_session(SessionStartRequest(device_id="dev_audio"))
                session_id = started["data"]["session_id"]
                await gateway.handle_message("dev_audio", {
                    "type": "audio_upload_begin",
                    "request_id": "req_audio_001",
                    "device_id": "dev_audio",
                    "session_id": session_id,
                    "data": {"format": "pcm_s16le", "sample_rate": 16000, "channels": 1, "bytes": 3200},
                }, conn)
                await gateway.handle_message("dev_audio", b"\x00\x01" * 1600, conn)
                await gateway.handle_message("dev_audio", {"type": "audio_upload_end", "session_id": session_id}, conn)
                await asyncio.sleep(0.05)
                ctx.events = conn.events
                ctx.mock_calls = {"asr": asr.calls, "agent": agent.calls, "tts": tts.calls}
                ctx.assert_equal("asr_called_once", len(asr.calls), 1)
                ctx.assert_equal("agent_called_once", len(agent.calls), 1)
                ctx.assert_equal("tts_called_twice", len(tts.calls), 2)
                ctx.assert_true("asr_result_event", conn.has("asr_result"))
                ctx.assert_true("reply_sentence_event", conn.has("reply_sentence"))
                ctx.assert_true("tts_chunk_begin_event", conn.has("tts_chunk_begin"))
                ctx.assert_true("binary_downlink", len(conn.binary_messages) >= 1)
                ctx.assert_equal("final_state_idle", conn.last("session_state")["data"]["state"], "idle")
                ctx.assert_equal("final_hint_listening", conn.last("session_state")["data"]["device_state_hint"], "listening")
            asyncio.run(run())
        self.run_case("case_05_normal_pcm_audio_turn", body)

    def test_case_06_multi_turn_same_session(self):
        def body(ctx):
            sink = RecordingEventSink()
            agent = MockAgent(deltas=["第一句。"])
            manager = SessionManager(agent, asr_client=MockAsr("第一轮"), tts_client=MockTts(), event_sink=sink)
            session_id = manager.start_session(SessionStartRequest(device_id="dev_multi"))["data"]["session_id"]
            first = manager.handle_audio(audio_request("dev_multi", session_id))
            manager.asr_client.text = "第二轮"
            second = manager.handle_audio(audio_request("dev_multi", session_id))
            ctx.events = [event.to_dict() for event in sink.events]
            ctx.mock_calls = {"agent": agent.calls}
            ctx.assert_equal("same_session_first", first["data"]["session_id"], session_id)
            ctx.assert_equal("same_session_second", second["data"]["session_id"], session_id)
            ctx.assert_true("turn_ids_different", first["data"]["turn_id"] != second["data"]["turn_id"])
            ctx.assert_equal("agent_called_twice", len(agent.calls), 2)
            ctx.assert_equal("session_still_active", manager.get_status(type("Req", (), {"device_id": "dev_multi"})())["data"]["session_id"], session_id)
        self.run_case("case_06_multi_turn_same_session", body)

    def test_case_07_stop_control_exact_match(self):
        def body(ctx):
            for text in STOP_COMMANDS:
                result = precheck_intent(text)
                ctx.assert_equal(f"{text}_route", result.intent_type, "stop_control")
                ctx.assert_equal(f"{text}_agent", result.should_call_agent, False)
                ctx.assert_equal(f"{text}_hint", result.device_action_hint, "stop_playback")
        self.run_case("case_07_stop_control_exact_match", body)

    def test_case_08_no_false_positive_control(self):
        def body(ctx):
            texts = ["不是让你停下", "别停下，继续", "等会儿再停下", "我不是要暂停", "暂停一下这个想法，继续说"]
            for text in texts:
                result = precheck_intent(text)
                ctx.assert_equal(f"{text}_route", result.intent_type, "normal_user_request")
                ctx.assert_equal(f"{text}_agent", result.should_call_agent, True)
        self.run_case("case_08_no_false_positive_control", body)

    def test_case_09_feedback_goes_to_agent(self):
        def body(ctx):
            for text in FEEDBACK_HINTS:
                result = precheck_intent(text)
                ctx.assert_equal(f"{text}_route", result.intent_type, "normal_user_request")
                ctx.assert_equal(f"{text}_agent", result.should_call_agent, True)
                ctx.assert_equal(f"{text}_feedback_hint", result.metadata["possible_feedback"], True)
            agent = MockAgent(deltas=["收到。"])
            manager = SessionManager(agent, asr_client=MockAsr("以后回答短一点"), tts_client=MockTts(), event_sink=RecordingEventSink())
            session_id = manager.start_session(SessionStartRequest(device_id="dev_feedback"))["data"]["session_id"]
            response = manager.handle_audio(audio_request("dev_feedback", session_id))
            ctx.mock_calls = {"agent": agent.calls}
            ctx.assert_true("response_ok", response["ok"])
            ctx.assert_equal("agent_called", len(agent.calls), 1)
            ctx.assert_equal("metadata_hint", agent.calls[0]["metadata"]["possible_feedback"], True)
        self.run_case("case_09_feedback_goes_to_agent", body)

    def test_case_10_sentence_max_chars_split(self):
        def body(ctx):
            long_text = "明天我们可以先去附近的公园散步然后再找一家安静的咖啡店坐一会儿"
            sentences, remainder = consume_complete_sentences(long_text)
            ctx.artifacts["sentences"] = sentences
            ctx.assert_true("split_before_flush", len(sentences) >= 1)
            ctx.assert_true("first_within_hard_max", len(sentences[0]) <= 32)
            ctx.assert_true("remainder_valid", isinstance(remainder, str))
        self.run_case("case_10_sentence_max_chars_split", body)

    def test_case_11_tts_partial_failure(self):
        def body(ctx):
            sink = RecordingEventSink()
            tts = MockTts(fail_on_seq={2})
            manager = SessionManager(
                MockAgent(deltas=["第一句。", "第二句。", "第三句。"]),
                asr_client=MockAsr("说三句"),
                tts_client=tts,
                event_sink=sink,
            )
            session_id = manager.start_session(SessionStartRequest(device_id="dev_tts_partial"))["data"]["session_id"]
            response = manager.handle_audio(audio_request("dev_tts_partial", session_id))
            events = [event.to_dict() for event in sink.events]
            ctx.events = events
            ctx.mock_calls = {"tts": tts.calls}
            ctx.assert_true("response_ok", response["ok"])
            ctx.assert_equal("tts_called_three", len(tts.calls), 3)
            ctx.assert_true("tts_error_seq2", any(e["type"] == "error" and e["data"].get("seq") == 2 for e in events))
            ctx.assert_true("seq3_chunk_sent", any(e["type"] == "tts_chunk_begin" and e["data"].get("seq") == 3 for e in events))
            ctx.assert_true("tts_done_sent", any(e["type"] == "tts_done" for e in events))
        self.run_case("case_11_tts_partial_failure", body)

    def test_case_12_local_stop_closes_session(self):
        def body(ctx):
            manager = SessionManager(MockAgent(), asr_client=MockAsr(), tts_client=MockTts())
            session_id = manager.start_session(SessionStartRequest(device_id="dev_stop"))["data"]["session_id"]
            stopped = manager.handle_event(SessionEventRequest("dev_stop", session_id, None, DeviceEventType.LOCAL_STOP))
            ctx.artifacts["response"] = stopped
            ctx.assert_true("stopped_ok", stopped["ok"])
            ctx.assert_equal("session_closed_state", stopped["data"]["state"], "idle")
            ctx.assert_equal("active_session_none", manager.get_status(type("Req", (), {"device_id": "dev_stop"})())["data"]["session_id"], None)
        self.run_case("case_12_local_stop_closes_session", body)

    def test_case_13_playback_done_keeps_session(self):
        def body(ctx):
            manager = SessionManager(MockAgent(deltas=["继续。"]), asr_client=MockAsr(), tts_client=MockTts())
            session_id = manager.start_session(SessionStartRequest(device_id="dev_playback"))["data"]["session_id"]
            event = manager.handle_event(SessionEventRequest("dev_playback", session_id, "turn_1", DeviceEventType.PLAYBACK_DONE))
            response = manager.handle_audio(audio_request("dev_playback", session_id))
            ctx.assert_true("event_ok", event["ok"])
            ctx.assert_equal("session_kept", manager.get_status(type("Req", (), {"device_id": "dev_playback"})())["data"]["session_id"], session_id)
            ctx.assert_true("next_audio_ok", response["ok"])
        self.run_case("case_13_playback_done_keeps_session", body)

    def test_case_14_audio_upload_errors(self):
        def body(ctx):
            async def run():
                gateway, manager, registry = make_gateway()
                registry.register_or_update(device_id="dev_err", client_config={"chip_id": "chip_err"})
                conn = FakeWsConnection()
                await gateway.register("dev_err", conn)
                session_id = manager.start_session(SessionStartRequest(device_id="dev_err"))["data"]["session_id"]
                await gateway.handle_message("dev_err", {"type": "audio_upload_begin", "session_id": session_id, "data": {"bytes": 3200}}, conn)
                await gateway.handle_message("dev_err", {"type": "audio_upload_end", "session_id": session_id}, conn)
                await gateway.handle_message("dev_err", {"type": "audio_upload_begin", "session_id": "wrong", "data": {"bytes": 3200}}, conn)
                await gateway.handle_message("dev_err", {"type": "audio_upload_begin", "session_id": session_id, "data": {"bytes": gateway.max_audio_upload_bytes + 1}}, conn)
                await gateway.handle_message("dev_err", {"type": "audio_upload_begin", "session_id": session_id, "data": {"bytes": 3200}}, conn)
                gateway._pending_uploads["dev_err"]["started_at"] -= 10
                gateway._cleanup_upload_timeouts()
                ctx.events = conn.events
                codes = [e["data"].get("code") for e in conn.events if e["type"] == "error"]
                ctx.artifacts["codes"] = codes
                ctx.assert_true("audio_empty", "audio_empty" in codes)
                ctx.assert_true("session_expired", "session_expired" in codes)
                ctx.assert_true("audio_too_large", "audio_too_large" in codes)
                ctx.assert_equal("timeout_cleanup", gateway._pending_uploads.get("dev_err"), None)
            asyncio.run(run())
        self.run_case("case_14_audio_upload_errors", body)

    def test_case_15_asr_empty(self):
        def body(ctx):
            sink = RecordingEventSink()
            agent = MockAgent()
            tts = MockTts()
            manager = SessionManager(agent, asr_client=MockAsr(""), tts_client=tts, event_sink=sink)
            session_id = manager.start_session(SessionStartRequest(device_id="dev_asr_empty"))["data"]["session_id"]
            response = manager.handle_audio(audio_request("dev_asr_empty", session_id))
            events = [event.to_dict() for event in sink.events]
            ctx.events = events
            ctx.mock_calls = {"agent": agent.calls, "tts": tts.calls}
            ctx.assert_equal("error_code", response["error"]["code"], "ASR_FAILED")
            ctx.assert_equal("agent_not_called", len(agent.calls), 0)
            ctx.assert_equal("tts_not_called", len(tts.calls), 0)
            ctx.assert_true("asr_empty_event", any(e["type"] == "error" and e["data"].get("phase") == "asr_empty" for e in events))
            ctx.assert_equal("final_state_idle", events[-1]["data"]["state"], "idle")
        self.run_case("case_15_asr_empty", body)

    def test_case_16_agent_error_timeout(self):
        def body(ctx):
            for name, agent, expected in (
                ("agent_error", MockAgent(error=RuntimeError("mock agent error")), "AGENT_RUN_FAILED"),
                ("agent_timeout", MockAgent(timeout=True), "AGENT_TIMEOUT"),
            ):
                sink = RecordingEventSink()
                manager = SessionManager(agent, asr_client=MockAsr("问答"), tts_client=MockTts(), event_sink=sink)
                session_id = manager.start_session(SessionStartRequest(device_id=f"dev_{name}"))["data"]["session_id"]
                response = manager.handle_audio(audio_request(f"dev_{name}", session_id))
                events = [event.to_dict() for event in sink.events]
                ctx.events.extend(events)
                ctx.assert_equal(f"{name}_code", response["error"]["code"], expected)
                ctx.assert_true(f"{name}_event", any(e["type"] == "error" and e["data"].get("phase") == name for e in events))
                ctx.assert_equal(f"{name}_idle", events[-1]["data"]["state"], "idle")
        self.run_case("case_16_agent_error_timeout", body)

    def test_case_17_ws_reconnect_same_device(self):
        def body(ctx):
            async def run():
                with tempfile.TemporaryDirectory() as tmp:
                    registry = DeviceRegistry(Path(tmp) / "devices.jsonl")
                    registry.register_or_update(device_id="dev_reconnect", client_config={"chip_id": "chip_reconnect"})
                    gateway = WebSocketMediaGateway(device_registry=registry)
                    c1, c2 = FakeWsConnection(), FakeWsConnection()
                    await gateway.register("__pending__:c1", c1)
                    await gateway.handle_message("__pending__:c1", {"type": "device_hello", "device_id": "dev_reconnect"}, c1)
                    await gateway.register("__pending__:c2", c2)
                    await gateway.handle_message("__pending__:c2", {"type": "device_hello", "device_id": "dev_reconnect"}, c2)
                    await gateway.send_event_async("dev_reconnect", make_event("session_state", "dev_reconnect", {"state": "idle"}))
                    ctx.assert_true("client1_closed", c1.closed)
                    ctx.assert_equal("single_connection", len(gateway._connections["dev_reconnect"]), 1)
                    ctx.assert_equal("event_only_client2", c2.last("session_state")["data"]["state"], "idle")
            asyncio.run(run())
        self.run_case("case_17_ws_reconnect_same_device", body)

    def test_case_18_device_init_registry_recovery(self):
        def body(ctx):
            async def run():
                with tempfile.TemporaryDirectory() as tmp:
                    registry = DeviceRegistry(Path(tmp) / "devices.jsonl")
                    registry.register_or_update(
                        device_id="dev_test_001",
                        client_config={"data": {"chip_id": "chip_test_001", "mac_hash": "mac_hash_001"}},
                    )
                    gateway = WebSocketMediaGateway(device_registry=registry)
                    conn = FakeWsConnection()
                    await gateway.register("__pending__:recover", conn)
                    device_id = await gateway.handle_message("__pending__:recover", {
                        "type": "device_init",
                        "device_id": None,
                        "data": {"chip_id": "chip_test_001", "mac_hash": "mac_hash_001"},
                    }, conn)
                    ctx.events = conn.events
                    ctx.assert_equal("recovered_device_id", device_id, "dev_test_001")
                    ctx.assert_equal("registered_old_id", conn.first("device_registered")["device_id"], "dev_test_001")
            asyncio.run(run())
        self.run_case("case_18_device_init_registry_recovery", body)

    def test_case_19_unknown_device_hello(self):
        def body(ctx):
            async def run():
                with tempfile.TemporaryDirectory() as tmp:
                    gateway = WebSocketMediaGateway(device_registry=DeviceRegistry(Path(tmp) / "devices.jsonl"))
                    conn = FakeWsConnection()
                    await gateway.register("__pending__:unknown", conn)
                    await gateway.handle_message("__pending__:unknown", {"type": "device_hello", "device_id": "dev_unknown"}, conn)
                    ctx.events = conn.events
                    ctx.assert_equal("error_code", conn.first("error")["data"]["code"], "device_not_registered")
                    ctx.assert_equal("no_config_result", conn.has("config_result"), False)
            asyncio.run(run())
        self.run_case("case_19_unknown_device_hello", body)

    def test_case_20_healthz_internal(self):
        def body(ctx):
            app = DeviceAudioApp(SessionManager(MockAgent(), asr_client=MockAsr(), tts_client=MockTts()))

            class Handler(DeviceRequestHandler):
                device_app = app

            server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
            thread = threading.Thread(target=server.serve_forever, daemon=True)
            thread.start()
            try:
                url = f"http://127.0.0.1:{server.server_address[1]}/healthz"
                body = json.loads(urllib.request.urlopen(url, timeout=5).read().decode("utf-8"))
                ctx.artifacts["healthz"] = body
                ctx.assert_equal("ok", body["ok"], True)
                ctx.assert_equal("service", body["service"], "pixel-soul-cloud")
                ctx.assert_equal("status", body["status"], "ok")
            finally:
                server.shutdown()
                server.server_close()
                thread.join(timeout=2)
        self.run_case("case_20_healthz_internal", body)


class CaseContext:
    def __init__(self, case):
        self.case = case
        self.duration_ms = 0
        self.events = []
        self.assertions = []
        self.mock_calls = {}
        self.artifacts = {}
        self.errors = []

    def assert_equal(self, name, actual, expected):
        ok = actual == expected
        self.assertions.append({"name": name, "ok": ok, "expected": expected, "actual": actual})
        if not ok:
            raise AssertionError(f"{name}: expected {expected!r}, got {actual!r}")

    def assert_true(self, name, actual):
        ok = bool(actual)
        self.assertions.append({"name": name, "ok": ok, "expected": True, "actual": actual})
        if not ok:
            raise AssertionError(f"{name}: expected truthy, got {actual!r}")

    def to_dict(self):
        return {
            "case": self.case,
            "ok": not self.errors and all(item["ok"] for item in self.assertions),
            "duration_ms": self.duration_ms,
            "events": self.events,
            "assertions": self.assertions,
            "mock_calls": self.mock_calls,
            "artifacts": self.artifacts,
            "errors": self.errors,
        }


class CaseRecorder:
    def __init__(self, root):
        timestamp = time.strftime("%Y%m%d_%H%M%S")
        self.run_dir = root / f"{timestamp}_{uuid4()}_cloud_v04_mock_cases"
        self.run_dir.mkdir(parents=True, exist_ok=True)
        self.results = []

    def write_case(self, ctx):
        payload = ctx.to_dict()
        self.results.append(payload)
        (self.run_dir / f"{ctx.case}.json").write_text(json.dumps(payload, ensure_ascii=False, indent=2), encoding="utf-8")

    def write_summary(self):
        total = len(self.results)
        passed = sum(1 for item in self.results if item["ok"])
        summary = {
            "suite": "cloud_v04_mock_cases",
            "total": total,
            "passed": passed,
            "failed": total - passed,
            "duration_ms": sum(item["duration_ms"] for item in self.results),
            "cases": [
                {
                    "case": item["case"],
                    "ok": item["ok"],
                    "duration_ms": item["duration_ms"],
                    "assertions_total": len(item["assertions"]),
                    "assertions_failed": sum(1 for assertion in item["assertions"] if not assertion["ok"]),
                }
                for item in self.results
            ],
        }
        (self.run_dir / "summary.json").write_text(json.dumps(summary, ensure_ascii=False, indent=2), encoding="utf-8")
        lines = [
            "# Cloud v0.4 Mock Cases",
            "",
            f"total: {total}",
            f"passed: {passed}",
            f"failed: {total - passed}",
            "",
        ]
        lines.extend(f"- {item['case']}: {'PASS' if item['ok'] else 'FAIL'}" for item in self.results)
        (self.run_dir / "summary.md").write_text("\n".join(lines) + "\n", encoding="utf-8")


class FakeWsConnection:
    def __init__(self):
        self.events = []
        self.raw_messages = []
        self.binary_messages = []
        self.closed = False

    async def send(self, payload):
        if isinstance(payload, bytes):
            self.binary_messages.append({"bytes": len(payload)})
            return
        self.raw_messages.append(payload)
        self.events.append(json.loads(payload))

    async def close(self):
        self.closed = True

    def first(self, event_type):
        return next(event for event in self.events if event["type"] == event_type)

    def last(self, event_type):
        return [event for event in self.events if event["type"] == event_type][-1]

    def has(self, event_type):
        return any(event["type"] == event_type for event in self.events)


class MockAsr:
    def __init__(self, text="明天去哪玩", error=None):
        self.text = text
        self.error = error
        self.calls = []

    def transcribe(self, audio_ref, **kwargs):
        self.calls.append({"audio_ref": audio_ref, **kwargs})
        if self.error:
            raise self.error
        return AsrTranscriptionResult("completed", self.text, "zh-CN", 1000, [], None)


class MockAgent:
    def __init__(self, deltas=None, run_summary=None, error=None, timeout=False):
        self.deltas = deltas or ["好的。"]
        self.run_summary = run_summary
        self.error = error
        self.timeout = timeout
        self.calls = []

    def run(self, task, workspace, **kwargs):
        self.calls.append({"task": task, "workspace": workspace, **kwargs})
        if self.timeout:
            raise TimeoutError("mock agent timeout")
        if self.error:
            raise self.error
        return AgentRunResult("completed", self.run_summary or "".join(self.deltas), [], None, {})

    def run_streaming(self, task, workspace, **kwargs):
        self.calls.append({"task": task, "workspace": workspace, **kwargs})
        if self.timeout:
            raise TimeoutError("mock agent timeout")
        if self.error:
            raise self.error
        full = ""
        for delta in self.deltas:
            full += delta
            yield {"delta": delta, "first_token_ms": 1.0}
        yield {"done": True, "full_text": full, "done_ms": 2.0, "first_token_ms": 1.0}


class MockTts:
    def __init__(self, fail_on_seq=None):
        self.fail_on_seq = fail_on_seq or set()
        self.calls = []

    def synthesize(self, text, **kwargs):
        seq = len(self.calls) + 1
        self.calls.append({"seq": seq, "text": text, **kwargs})
        if seq in self.fail_on_seq:
            raise RuntimeError("mock tts error")
        return TtsSynthesisResult("completed", f"mock://tts/{seq}.wav", "wav", 100, None)


def make_gateway(asr=None, agent=None, tts=None):
    registry = DeviceRegistry(Path(tempfile.mkdtemp()) / "devices.jsonl")
    gateway = WebSocketMediaGateway(device_registry=registry)
    manager = SessionManager(agent or MockAgent(), asr_client=asr or MockAsr(), tts_client=tts or MockTts(), event_sink=gateway)
    gateway.session_manager = manager
    return gateway, manager, registry


def audio_request(device_id, session_id):
    return SessionAudioRequest(
        audio_ref="/tmp/input.wav",
        workspace="/workspace/project",
        device_id=device_id,
        session_id=session_id,
        metadata={"source": "test"},
        timeout_ms=30000,
    )


def make_event(event_type, device_id, data):
    from session.events import SessionEvent

    return SessionEvent(type=event_type, device_id=device_id, session_id=None, data=data)


if __name__ == "__main__":
    unittest.main()
