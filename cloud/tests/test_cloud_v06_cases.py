import asyncio
import json
import os
import shutil
import subprocess
import sys
import tempfile
import threading
import time
import unittest
import urllib.error
import urllib.request
from http.server import ThreadingHTTPServer
from pathlib import Path
from uuid import uuid4
import hashlib

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))

from app.device_api import DeviceAudioApp, create_default_app
from app.server import DeviceRequestHandler
from app.ws_media_gateway import WebSocketMediaGateway
from audio import normalize_to_pcm_s16le
from clients.agent_client import AgentClient, ResourceResolver
from clients.agent_client.types import AgentRunResult
from clients.asr_client import AsrClient
from clients.asr_client.types import AsrTranscriptionResult
from clients.tts_client import TtsClient
from clients.tts_client.types import TtsSynthesisResult
from common import DeviceRegistry, HermesSessionExporter, TraceArchive
from session import SessionAudioRequest, SessionManager, SessionStartRequest


APP_TEST_ROOT = ROOT / "tests" / "app_test"
AUDIO_TEMPLATE = Path("/mnt/c/Users/ZTY/Downloads/audio_template.wav")
AUDIO_T1 = Path("/mnt/c/Users/ZTY/Downloads/audio_t1.wav")
AUDIO_T2 = Path("/mnt/c/Users/ZTY/Downloads/audio_t2.wav")


class CloudV06CasesTest(unittest.TestCase):
    results = []

    @classmethod
    def tearDownClass(cls):
        if not cls.results:
            return
        run_dir = APP_TEST_ROOT / f"{_ts()}_{uuid4()}_cloud_v06_summary"
        run_dir.mkdir(parents=True, exist_ok=True)
        summary = {
            "suite": "cloud_v06_cases",
            "total": len(cls.results),
            "passed": sum(1 for item in cls.results if item["ok"]),
            "failed": sum(1 for item in cls.results if not item["ok"]),
            "cases": cls.results,
        }
        _write_json(run_dir / "summary.json", summary)
        _write_text(run_dir / "summary.md", _summary_md(summary))

    def run_case(self, name, func, *, allow_recorded_failure=False):
        ctx = CaseContext(name)
        started = time.monotonic()
        try:
            func(ctx)
        except Exception as exc:
            ctx.errors.append({"type": type(exc).__name__, "message": str(exc)})
            if not allow_recorded_failure:
                raise
        finally:
            ctx.timing["duration_ms"] = int((time.monotonic() - started) * 1000)
            ctx.write()
            self.results.append({"case": name, "ok": ctx.ok, "dir": str(ctx.dir)})

    def test_case_21_legacy_rest_disabled(self):
        def body(ctx):
            old = os.environ.pop("CLOUD_ENABLE_LEGACY_REST", None)
            app = DeviceAudioApp(SessionManager(MockAgent(), asr_client=MockAsr(), tts_client=MockTts()))

            class Handler(DeviceRequestHandler):
                device_app = app

            server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
            thread = threading.Thread(target=server.serve_forever, daemon=True)
            thread.start()
            try:
                base = f"http://127.0.0.1:{server.server_address[1]}"
                health = _http_json(base + "/healthz")
                config_status = _http_status(base + "/v1/device/config")
                start_status = _http_status(
                    base + "/v1/session/start",
                    data=json.dumps({"device_id": "dev-http"}).encode("utf-8"),
                )
                ctx.request = {"paths": ["/healthz", "/v1/device/config", "/v1/session/start"]}
                ctx.response = {"health": health, "config_status": config_status, "start_status": start_status}
                ctx.assert_equal("healthz_ok", health["ok"], True)
                ctx.assert_equal("config_disabled", config_status, 404)
                ctx.assert_equal("session_disabled", start_status, 404)
            finally:
                server.shutdown()
                server.server_close()
                thread.join(timeout=2)
                if old is not None:
                    os.environ["CLOUD_ENABLE_LEGACY_REST"] = old

        self.run_case("case_21_legacy_rest_disabled", body)

    def test_case_24_agent_session_key_device_session(self):
        def body(ctx):
            agent = MockAgent()
            manager = SessionManager(agent, asr_client=MockAsr(), tts_client=MockTts())
            started = manager.start_session(SessionStartRequest(device_id="dev-key"))
            session_id = started["data"]["session_id"]
            expected = hashlib.sha256(f"dev-key:{session_id}".encode("utf-8")).hexdigest()
            response = manager.handle_audio(_audio_request("dev-key", session_id))
            ctx.response = response
            ctx.mock_calls = {"agent": agent.calls}
            ctx.assert_equal("session_key", started["data"]["agent_session_key"], expected)
            ctx.assert_equal("agent_key", agent.calls[0]["agent_session_key"], expected)
            ctx.assert_true("no_user_id", "user_id" not in agent.calls[0])

        self.run_case("case_24_agent_session_key_device_session", body)

    def test_case_25_cloud_state_has_no_listening(self):
        def body(ctx):
            sink = RecordingSink()
            manager = SessionManager(MockAgent(), asr_client=MockAsr(), tts_client=MockTts(), event_sink=sink)
            session_id = manager.start_session(SessionStartRequest(device_id="dev-state"))["data"]["session_id"]
            response = manager.handle_audio(_audio_request("dev-state", session_id))
            events = [event.to_dict() for event in sink.events]
            ctx.events = events
            ctx.response = response
            states = [event.get("data", {}).get("state") for event in events]
            cloud_states = [event.get("data", {}).get("cloud_state") for event in events]
            ctx.assert_true("response_ok", response["ok"])
            ctx.assert_true("no_state_listening", "listening" not in states)
            ctx.assert_true("no_cloud_state_listening", "listening" not in cloud_states)
            ctx.assert_true("hint_can_listen", any(e.get("data", {}).get("device_state_hint") == "listening" for e in events))

        self.run_case("case_25_cloud_state_has_no_listening", body)

    def test_case_04_cold_start_warmup_pcm(self):
        def body(ctx):
            async def run():
                gateway = WebSocketMediaGateway(device_registry=DeviceRegistry(Path(tempfile.mkdtemp()) / "devices.jsonl"))
                manager = SessionManager(MockAgent(summary="我在"), asr_client=MockAsr(), tts_client=MockTts(), event_sink=gateway)
                gateway.session_manager = manager
                conn = FakeWs()
                await gateway.register("dev-warm", conn)
                await gateway.handle_message("dev-warm", {
                    "type": "session_start",
                    "device_id": "dev-warm",
                    "data": {"cold_start_warmup": True},
                }, conn)
                ctx.events = conn.events
                ctx.artifacts = {"binary_messages": conn.binary_messages}
                ctx.assert_true("chunk_begin", conn.has("tts_chunk_begin"))
                ctx.assert_true("binary_pcm", sum(item["bytes"] for item in conn.binary_messages) > 0)
                ctx.assert_true("chunk_end", conn.has("tts_chunk_end"))
                ctx.assert_true("tts_done", conn.has("tts_done"))
            asyncio.run(run())

        self.run_case("case_04_cold_start_warmup_pcm", body)

    def test_case_26_audio_upload_size_mismatch(self):
        def body(ctx):
            async def run():
                gateway = WebSocketMediaGateway()
                asr = MockAsr()
                manager = SessionManager(MockAgent(), asr_client=asr, tts_client=MockTts(), event_sink=gateway)
                gateway.session_manager = manager
                conn = FakeWs()
                await gateway.register("dev-mismatch", conn)
                session_id = manager.start_session(SessionStartRequest(device_id="dev-mismatch"))["data"]["session_id"]
                await gateway.handle_message("dev-mismatch", {
                    "type": "audio_upload_begin",
                    "session_id": session_id,
                    "data": {"format": "pcm_s16le", "sample_rate": 16000, "channels": 1, "bytes": 4},
                }, conn)
                await gateway.handle_message("dev-mismatch", b"\x00\x01", conn)
                await gateway.handle_message("dev-mismatch", {"type": "audio_upload_end", "session_id": session_id}, conn)
                ctx.events = conn.events
                ctx.mock_calls = {"asr": asr.calls}
                ctx.assert_equal("error_code", conn.first("error")["data"]["code"], "audio_size_mismatch")
                ctx.assert_equal("asr_not_called", len(asr.calls), 0)
            asyncio.run(run())

        self.run_case("case_26_audio_upload_size_mismatch", body)

    def test_case_27_multi_device_session_isolation(self):
        def body(ctx):
            agent = MockAgent()
            manager = SessionManager(agent, asr_client=MockAsr(), tts_client=MockTts())
            same_session = "shared-session-id"
            first = manager.handle_audio_streaming(_audio_request("dev-a", same_session))
            second = manager.handle_audio_streaming(_audio_request("dev-b", same_session))
            key_a = hashlib.sha256(b"dev-a:shared-session-id").hexdigest()
            key_b = hashlib.sha256(b"dev-b:shared-session-id").hexdigest()
            ctx.response = {"first": first, "second": second}
            ctx.mock_calls = {"agent": agent.calls}
            ctx.assert_true("both_ok", first["ok"] and second["ok"])
            ctx.assert_equal("key_a", agent.calls[0]["agent_session_key"], key_a)
            ctx.assert_equal("key_b", agent.calls[1]["agent_session_key"], key_b)
            ctx.assert_true("keys_different", key_a != key_b)

        self.run_case("case_27_multi_device_session_isolation", body)

    def test_case_real_00_environment_smoke(self):
        def body(ctx):
            _copy_audio_inputs(ctx)
            ffmpeg = subprocess.run(["ffmpeg", "-version"], capture_output=True, text=True, timeout=10)
            ctx.real_calls["ffmpeg"] = {"returncode": ffmpeg.returncode, "stdout_head": ffmpeg.stdout[:200], "stderr": ffmpeg.stderr[:200]}
            ctx.assert_equal("ffmpeg_ok", ffmpeg.returncode, 0)
            _convert_audio(AUDIO_T1, ctx.dir / "audio_t1_16k_mono.pcm")
            _convert_audio(AUDIO_T2, ctx.dir / "audio_t2_16k_mono.pcm")
            ctx.assert_true("t1_pcm", (ctx.dir / "audio_t1_16k_mono.pcm").is_file())
            ctx.assert_true("t2_pcm", (ctx.dir / "audio_t2_16k_mono.pcm").is_file())

        self.run_case("case_real_00_environment_smoke", body)

    def test_case_real_02_tts_pcm_smoke(self):
        def body(ctx):
            _copy_audio_inputs(ctx)
            try:
                resolver = ResourceResolver(ROOT / "configs" / "resources.json")
                tts = TtsClient(resolver)
                result = tts.synthesize("我在", timeout_ms=120000, metadata=_tts_metadata())
                normalized = normalize_to_pcm_s16le(
                    result.audio_url,
                    ctx.dir / "normalized_tts.pcm",
                    original_output_path=ctx.dir / "voxcpm2_generated.wav",
                )
                ctx.real_calls["tts"] = {"audio_url": result.audio_url, "format": result.format}
                ctx.response = {"bytes": normalized.bytes, "duration_ms": normalized.duration_ms}
                ctx.assert_true("generated_wav", (ctx.dir / "voxcpm2_generated.wav").is_file())
                ctx.assert_true("normalized_pcm", (ctx.dir / "normalized_tts.pcm").is_file())
            except Exception as exc:
                ctx.errors.append({"type": type(exc).__name__, "message": str(exc), "phase": "real_tts"})
                _write_hermes_missing(ctx.dir, "not_applicable_real_tts_only")

        self.run_case("case_real_02_tts_pcm_smoke", body, allow_recorded_failure=True)

    def test_case_real_04b_mock_asr_mock_agent_real_tts(self):
        def body(ctx):
            _copy_audio_inputs(ctx)
            try:
                _convert_audio(AUDIO_T2, ctx.dir / "audio_t2_16k_mono.pcm")
                resolver = ResourceResolver(ROOT / "configs" / "resources.json")
                manager = SessionManager(MockAgent(summary="明天可以去公园玩。"), asr_client=MockAsr("咋们明天去哪里玩啊"), tts_client=TtsClient(resolver))
                session_id = manager.start_session(SessionStartRequest(device_id="dev-real-tts"))["data"]["session_id"]
                response = manager.handle_audio(_audio_request("dev-real-tts", session_id, ctx.dir / "audio_t2_16k_mono.pcm"))
                ctx.response = response
                ctx.session_events = (response.get("data") or {}).get("session_events") or []
                _copy_tts_outputs(response, ctx.dir)
                ctx.assert_true("response_ok", response["ok"])
                ctx.assert_true("tts_wav_saved", any(ctx.dir.glob("tts_original_seq*.wav")))
            except Exception as exc:
                ctx.errors.append({"type": type(exc).__name__, "message": str(exc), "phase": "mock_asr_agent_real_tts"})
                _write_hermes_missing(ctx.dir, "real_tts_failed_before_hermes")

        self.run_case("case_real_04b_mock_asr_mock_agent_real_tts", body, allow_recorded_failure=True)

    def test_case_real_05_full_cloud_smoke(self):
        def body(ctx):
            _copy_audio_inputs(ctx)
            try:
                _convert_audio(AUDIO_T1, ctx.dir / "audio_t1_16k_mono.pcm")
                _convert_audio(AUDIO_T2, ctx.dir / "audio_t2_16k_mono.pcm")
                app = create_default_app(trace_archive_dir=ctx.dir / "trace_archive")
                started = app.start_session({"device_id": "dev-full-real", "request_id": "real-05-start"})
                session_id = started["data"]["session_id"]
                first = app.handle_session_audio(
                    audio_ref=str(ctx.dir / "audio_t1_16k_mono.pcm"),
                    metadata={"device_id": "dev-full-real", "session_id": session_id, "request_id": "real-05-t1", "audio_format": _pcm_format()},
                )
                second = app.handle_session_audio(
                    audio_ref=str(ctx.dir / "audio_t2_16k_mono.pcm"),
                    metadata={"device_id": "dev-full-real", "session_id": session_id, "request_id": "real-05-t2", "audio_format": _pcm_format()},
                )
                ctx.response = {"start": started, "audio_t1": first, "audio_t2": second}
                for item in (first, second):
                    trace_dir = Path((item.get("data") or {}).get("trace_dir") or "")
                    if trace_dir.is_dir():
                        _merge_trace_dir(trace_dir, ctx.dir)
                _export_hermes_from_response(second, ctx.dir)
                ctx.assert_true("t1_ok", first["ok"])
                ctx.assert_true("t2_ok", second["ok"])
                ctx.assert_true("hermes_export", (ctx.dir / "hermes_session.jsonl").is_file())
            except Exception as exc:
                ctx.errors.append({"type": type(exc).__name__, "message": str(exc), "phase": "full_cloud"})
                _write_hermes_missing(ctx.dir, "full_cloud_failed_or_no_export")

        self.run_case("case_real_05_full_cloud_smoke", body, allow_recorded_failure=True)


class CaseContext:
    def __init__(self, case):
        self.case = case
        self.dir = APP_TEST_ROOT / f"{_ts()}_{uuid4()}_{case}"
        self.dir.mkdir(parents=True, exist_ok=True)
        self.request = {}
        self.response = {}
        self.events = []
        self.session_events = []
        self.assertions = []
        self.mock_calls = {}
        self.real_calls = {}
        self.artifacts = {}
        self.errors = []
        self.timing = {}

    @property
    def ok(self):
        return not self.errors and all(item["ok"] for item in self.assertions)

    def assert_equal(self, name, actual, expected):
        ok = actual == expected
        self.assertions.append({"name": name, "ok": ok, "actual": actual, "expected": expected})
        if not ok:
            raise AssertionError(f"{name}: expected {expected!r}, got {actual!r}")

    def assert_true(self, name, actual):
        ok = bool(actual)
        self.assertions.append({"name": name, "ok": ok, "actual": actual, "expected": True})
        if not ok:
            raise AssertionError(f"{name}: expected truthy, got {actual!r}")

    def write(self):
        payload = {
            "case": self.case,
            "ok": self.ok,
            "assertions": self.assertions,
            "mock_calls": self.mock_calls,
            "real_calls": self.real_calls,
            "artifacts": self.artifacts,
            "errors": self.errors,
            "timing": self.timing,
        }
        _write_json(self.dir / f"{self.case}.json", payload)
        _write_json(self.dir / "request.json", self.request)
        _write_json(self.dir / "response.json", self.response)
        _write_json(self.dir / "reply_transform.json", _dig(self.response, "data", "reply_transform") or {})
        _write_json(self.dir / "timing.json", _dig(self.response, "data", "timing_ms") or self.timing)
        _write_jsonl(self.dir / "events.jsonl", self.events)
        session_events = self.session_events or _dig(self.response, "data", "session_events") or []
        _write_jsonl(self.dir / "session_events.jsonl", session_events if isinstance(session_events, list) else [])
        _write_text(self.dir / "asr.txt", str(_dig(self.response, "data", "asr_text") or ""))
        _write_text(self.dir / "agent_raw.txt", str(_dig(self.response, "data", "agent_summary") or ""))
        _write_text(self.dir / "reply_text.txt", str(_dig(self.response, "data", "reply_text") or ""))
        if not (self.dir / "device_registry.jsonl").exists():
            _write_text(self.dir / "device_registry.jsonl", "")
        if "real" in self.case and not (self.dir / "hermes_session.jsonl").exists() and not (self.dir / "hermes_session_missing.json").exists():
            _write_hermes_missing(self.dir, "no_hermes_export_found")
        _write_json(self.dir / "summary.json", payload)
        _write_text(self.dir / "summary.md", _case_md(payload))


class RecordingSink:
    def __init__(self):
        self.events = []
        self.binary_payloads = []

    def send_event(self, device_id, event):
        self.events.append(event)

    def send_binary(self, device_id, payload):
        self.binary_payloads.append(payload)

    def is_connected(self, device_id):
        return True


class FakeWs:
    def __init__(self):
        self.events = []
        self.binary_messages = []

    async def send(self, payload):
        if isinstance(payload, bytes):
            self.binary_messages.append({"bytes": len(payload)})
        else:
            self.events.append(json.loads(payload))

    def first(self, event_type):
        return next(event for event in self.events if event["type"] == event_type)

    def has(self, event_type):
        return any(event["type"] == event_type for event in self.events)


class MockAsr:
    def __init__(self, text="咋们明天去哪里玩啊"):
        self.text = text
        self.calls = []

    def transcribe(self, audio_ref, **kwargs):
        self.calls.append({"audio_ref": str(audio_ref), **kwargs})
        return AsrTranscriptionResult("completed", self.text, "zh-CN", 1000, [], None)


class MockAgent:
    def __init__(self, summary="明天可以去公园玩。"):
        self.summary = summary
        self.calls = []

    def run(self, task, workspace, **kwargs):
        self.calls.append({"task": task, "workspace": workspace, **kwargs})
        return AgentRunResult("completed", self.summary, [], None, {})

    def run_streaming(self, task, workspace, **kwargs):
        self.calls.append({"task": task, "workspace": workspace, **kwargs})
        yield {"delta": self.summary, "first_token_ms": 1.0}
        yield {"done": True, "full_text": self.summary, "done_ms": 2.0, "first_token_ms": 1.0}


class MockTts:
    def synthesize(self, text, **kwargs):
        return TtsSynthesisResult("completed", "mock://tts/v06.wav", "wav", 100, None)


def _audio_request(device_id, session_id, audio_ref="/tmp/input.wav"):
    return SessionAudioRequest(
        audio_ref=str(audio_ref),
        workspace="cloud_v06_test",
        device_id=device_id,
        session_id=session_id,
        metadata={"source": "v06_test", "audio_format": _pcm_format()},
        timeout_ms=120000,
    )


def _pcm_format():
    return {"format": "pcm_s16le", "sample_rate": 16000, "channels": 1, "bits_per_sample": 16}


def _tts_metadata():
    return {
        "use_prompt_text": True,
        "prompt_text_input": "你好，小智，咋们明天去哪里玩啊",
        "reference_wav_path_input": str(AUDIO_TEMPLATE),
    }


def _copy_audio_inputs(ctx):
    for path in (AUDIO_TEMPLATE, AUDIO_T1, AUDIO_T2):
        ctx.assert_true(f"{path.name}_exists", path.is_file())
        shutil.copyfile(path, ctx.dir / path.name)


def _convert_audio(source, target):
    subprocess.run(
        ["ffmpeg", "-y", "-i", str(source), "-ac", "1", "-ar", "16000", "-f", "s16le", str(target)],
        check=True,
        capture_output=True,
        text=True,
        timeout=60,
    )


def _copy_tts_outputs(response, target_dir):
    data = response.get("data") if isinstance(response.get("data"), dict) else {}
    for index, chunk in enumerate(data.get("tts_chunks") or [], start=1):
        source = Path(str(chunk.get("tts_original_path") or ""))
        if source.is_file():
            shutil.copyfile(source, target_dir / f"tts_original_seq{index}.wav")
        pcm = Path(str(chunk.get("pcm_path") or ""))
        if pcm.is_file():
            shutil.copyfile(pcm, target_dir / f"normalized_seq{index}.pcm")


def _merge_trace_dir(source, target):
    for name in ("hermes_session.jsonl", "hermes_session_import.json", "hermes_session_missing.json"):
        src = source / name
        if src.is_file() and not (target / name).exists():
            shutil.copyfile(src, target / name)


def _export_hermes_from_response(response, target_dir):
    hermes_session_id = _dig(response, "data", "hermes_session_id")
    if not isinstance(hermes_session_id, str) or not hermes_session_id:
        _write_hermes_missing(target_dir, "missing_hermes_session_id")
        return
    output = target_dir / "hermes_session.jsonl"
    proc = subprocess.run(
        ["hermes", "-p", "deepseek-v4-flash", "sessions", "export", "--session-id", hermes_session_id, str(output)],
        capture_output=True,
        text=True,
        timeout=60,
    )
    if proc.returncode == 0 and output.is_file() and output.stat().st_size > 0:
        _write_json(target_dir / "hermes_session_import.json", {
            "status": "exported",
            "hermes_session_id": hermes_session_id,
            "output_path": str(output),
            "stdout": proc.stdout[-500:],
        })
        missing = target_dir / "hermes_session_missing.json"
        if missing.exists():
            missing.unlink()
        return
    _write_json(target_dir / "hermes_session_import.json", {
        "status": "missing",
        "hermes_session_id": hermes_session_id,
        "returncode": proc.returncode,
        "stdout": proc.stdout[-500:],
        "stderr": proc.stderr[-500:],
    })
    _write_hermes_missing(target_dir, "hermes_cli_export_failed")


def _write_hermes_missing(path, message):
    _write_json(path / "hermes_session_import.json", {"status": "missing", "message": message})
    _write_json(path / "hermes_session_missing.json", {"message": message})


def _http_json(url):
    with urllib.request.urlopen(url, timeout=5) as response:
        return json.loads(response.read().decode("utf-8"))


def _http_status(url, data=None):
    req = urllib.request.Request(url, data=data, headers={"Content-Type": "application/json"} if data else {}, method="POST" if data else "GET")
    try:
        with urllib.request.urlopen(req, timeout=5) as response:
            return response.status
    except urllib.error.HTTPError as exc:
        return exc.code


def _dig(value, *keys):
    cur = value
    for key in keys:
        if not isinstance(cur, dict):
            return None
        cur = cur.get(key)
    return cur


def _write_json(path, payload):
    path.write_text(json.dumps(payload, ensure_ascii=False, indent=2), encoding="utf-8")


def _write_jsonl(path, records):
    path.write_text("".join(json.dumps(item, ensure_ascii=False) + "\n" for item in records), encoding="utf-8")


def _write_text(path, text):
    path.write_text(str(text), encoding="utf-8")


def _case_md(payload):
    return f"# {payload['case']}\n\nok: {payload['ok']}\nassertions: {len(payload['assertions'])}\nerrors: {len(payload['errors'])}\n"


def _summary_md(summary):
    lines = ["# Cloud v0.6 Cases", "", f"total: {summary['total']}", f"passed: {summary['passed']}", f"failed: {summary['failed']}", ""]
    lines.extend(f"- {item['case']}: {'PASS' if item['ok'] else 'FAIL'}" for item in summary["cases"])
    return "\n".join(lines) + "\n"


def _ts():
    return time.strftime("%Y%m%d_%H%M%S") + f"_{int((time.time() % 1) * 1000000):06d}"


if __name__ == "__main__":
    unittest.main()
