from __future__ import annotations

import asyncio
import io
import json
import sys
import tempfile
import types
import unittest
import wave
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from typing import Any

from cloud_new.clients.tts_client import (
    FunCosyVoice3VoicePreset,
    GptSovitsVoicePreset,
    TtsAudioRef,
    TtsClientConfig,
    TtsInputError,
    TtsOutputConfig,
    TtsRequest,
    TtsVoiceConfig,
    VoxCpm2VoicePreset,
    create_tts_client,
    load_tts_client_config,
    normalize_tts_audio,
)
from cloud_new.clients.tts_client.client_fun_cosyvoice3_gradio import DEFAULT_INSTRUCT_TEXT


class TtsClientSmokeTests(unittest.TestCase):
    def test_normalize_wav_to_pcm_s16le_16k_mono(self) -> None:
        wav_bytes = _make_wav_bytes(sample_rate=24000, channels=1, frames=2400)

        normalized = normalize_tts_audio(TtsAudioRef(bytes_data=wav_bytes, format="wav"))

        self.assertEqual(normalized.format, "pcm_s16le")
        self.assertEqual(normalized.sample_rate, 16000)
        self.assertEqual(normalized.channels, 1)
        self.assertEqual(normalized.bit_depth, 16)
        self.assertGreater(len(normalized.bytes_data), 0)

    def test_config_loads_fun_cosyvoice3_gradio_provider(self) -> None:
        with tempfile.TemporaryDirectory() as temp_dir:
            root = Path(temp_dir)
            prompt_wav = root / "prompt.wav"
            prompt_txt = root / "prompt.txt"
            config_path = root / "tts_client.config.json"
            prompt_wav.write_bytes(_make_wav_bytes(sample_rate=24000, channels=1, frames=24))
            prompt_txt.write_text("你好，小智", encoding="utf-8")
            config_path.write_text(
                """
                {
                  "default_provider": "fun_cosyvoice3_gradio",
                  "providers": {
                    "fun_cosyvoice3_gradio": {
                      "url": "https://example.invalid/gradio/",
                      "default_voice_id": "voice0",
                      "seed": 7,
                      "max_text_chars": 123,
                      "max_queue_size": 1,
                      "timeout_s": 12.5,
                      "voices": {
                        "voice0": {
                          "prompt_wav_path": "prompt.wav",
                          "prompt_text_path": "prompt.txt"
                        }
                      }
                    }
                  }
                }
                """,
                encoding="utf-8",
            )

            config = load_tts_client_config(config_path)

        self.assertEqual(config.provider, "fun_cosyvoice3_gradio")
        self.assertEqual(config.url, "https://example.invalid/gradio/")
        self.assertEqual(config.default_voice_id, "voice0")
        self.assertEqual(config.seed, 7)
        self.assertEqual(config.max_text_chars, 123)
        self.assertEqual(config.max_queue_size, 1)
        self.assertEqual(config.timeout_s, 12.5)
        self.assertEqual(config.voices["voice0"].prompt_text, "你好，小智")

    def test_config_loads_gpt_sovits_api_provider(self) -> None:
        with tempfile.TemporaryDirectory() as temp_dir:
            root = Path(temp_dir)
            prompt_wav = root / "prompt.wav"
            prompt_txt = root / "prompt.txt"
            config_path = root / "tts_client.config.json"
            prompt_wav.write_bytes(_make_wav_bytes(sample_rate=24000, channels=1, frames=24))
            prompt_txt.write_text("你好，小智", encoding="utf-8")
            config_path.write_text(
                """
                {
                  "default_provider": "gpt_sovits_api",
                  "providers": {
                    "gpt_sovits_api": {
                      "url": "http://127.0.0.1:9880/",
                      "gpt_path": "GPT_SoVITS/pretrained_models/s1v3.ckpt",
                      "sovits_path": "GPT_SoVITS/pretrained_models/v2Pro/s2Gv2ProPlus.pth",
                      "model_version": "v2ProPlus",
                      "default_voice_id": "voice0",
                      "default_text_language": "zh",
                      "top_k": 15,
                      "top_p": 0.6,
                      "temperature": 0.7,
                      "speed": 1.1,
                      "cut_punc": "",
                      "sample_steps": 32,
                      "if_sr": false,
                      "default_format": "wav",
                      "max_text_chars": 123,
                      "max_queue_size": 1,
                      "timeout_s": 12.5,
                      "voices": {
                        "voice0": {
                          "refer_wav_path": "prompt.wav",
                          "prompt_text_path": "prompt.txt",
                          "prompt_language": "zh"
                        }
                      }
                    }
                  }
                }
                """,
                encoding="utf-8",
            )

            config = load_tts_client_config(config_path)

        self.assertEqual(config.provider, "gpt_sovits_api")
        self.assertEqual(config.url, "http://127.0.0.1:9880/")
        self.assertEqual(config.gpt_path, "GPT_SoVITS/pretrained_models/s1v3.ckpt")
        self.assertEqual(config.sovits_path, "GPT_SoVITS/pretrained_models/v2Pro/s2Gv2ProPlus.pth")
        self.assertEqual(config.model_version, "v2ProPlus")
        self.assertEqual(config.default_voice_id, "voice0")
        self.assertEqual(config.default_text_language, "zh")
        self.assertEqual(config.top_k, 15)
        self.assertEqual(config.top_p, 0.6)
        self.assertEqual(config.temperature, 0.7)
        self.assertEqual(config.speed, 1.1)
        self.assertEqual(config.sample_steps, 32)
        self.assertIs(config.if_sr, False)
        self.assertEqual(config.voices["voice0"].refer_wav_path, str(prompt_wav))
        self.assertEqual(config.voices["voice0"].prompt_text, "你好，小智")
        self.assertEqual(config.voices["voice0"].prompt_language, "zh")

    def test_config_loads_voxcpm2_provider(self) -> None:
        with tempfile.TemporaryDirectory() as temp_dir:
            root = Path(temp_dir)
            prompt_wav = root / "prompt.wav"
            prompt_txt = root / "prompt.txt"
            config_path = root / "tts_client.config.json"
            prompt_wav.write_bytes(_make_wav_bytes(sample_rate=24000, channels=1, frames=24))
            prompt_txt.write_text("你好，小智", encoding="utf-8")
            config_path.write_text(
                """
                {
                  "default_provider": "voxcpm2",
                  "providers": {
                    "voxcpm2": {
                      "url": "https://example.invalid/voxcpm2/",
                      "default_voice_id": "voice0",
                      "mcp_tool_name": "generate_tts_audio",
                      "cfg_value": 1.5,
                      "do_normalize": true,
                      "denoise": false,
                      "upload_files": true,
                      "voices": {
                        "voice0": {
                          "reference_wav_path": "prompt.wav",
                          "prompt_text_path": "prompt.txt"
                        }
                      }
                    }
                  }
                }
                """,
                encoding="utf-8",
            )

            config = load_tts_client_config(config_path)

        self.assertEqual(config.provider, "voxcpm2")
        self.assertEqual(config.url, "https://example.invalid/voxcpm2/")
        self.assertEqual(config.default_voice_id, "voice0")
        self.assertEqual(config.mcp_tool_name, "generate_tts_audio")
        self.assertEqual(config.cfg_value, 1.5)
        self.assertIs(config.do_normalize, True)
        self.assertIs(config.denoise, False)
        self.assertIs(config.upload_files, True)
        self.assertEqual(config.voices["voice0"].prompt_text, "你好，小智")

    def test_factory_creates_gpt_sovits_api_client(self) -> None:
        client = create_tts_client(
            TtsClientConfig(
                provider="gpt-sovits-api",
                url="http://127.0.0.1:9880/",
                default_voice_id="voice0",
                voices={
                    "voice0": GptSovitsVoicePreset(
                        voice_id="voice0",
                        refer_wav_path="/tmp/prompt.wav",
                        prompt_text="你好，小智",
                        prompt_language="zh",
                    )
                },
            )
        )

        self.assertEqual(client.provider, "gpt_sovits_api")
        asyncio.run(client.close())

    def test_factory_rejects_unsupported_provider(self) -> None:
        with self.assertRaises(TtsInputError):
            create_tts_client(TtsClientConfig(provider="voxcpm_local"))

    def test_fun_cosyvoice3_gradio_synthesizes_with_documented_3s_clone_args(self) -> None:
        with tempfile.TemporaryDirectory() as temp_dir:
            root = Path(temp_dir)
            prompt_wav = root / "prompt.wav"
            output_wav = root / "output.wav"
            prompt_wav.write_bytes(_make_wav_bytes(sample_rate=24000, channels=1, frames=24))
            output_wav.write_bytes(_make_wav_bytes(sample_rate=24000, channels=1, frames=240))
            fake_module = _install_fake_gradio_client(output_wav)
            try:
                client = create_tts_client(
                    TtsClientConfig(
                        provider="fun_cosyvoice3_gradio",
                        url="https://example.invalid/gradio/",
                        default_voice_id="voice0",
                        seed=0,
                        max_queue_size=1,
                        timeout_s=3,
                        voices={
                            "voice0": FunCosyVoice3VoicePreset(
                                voice_id="voice0",
                                prompt_wav_path=str(prompt_wav),
                                prompt_text="你好，小智",
                            )
                        },
                    )
                )

                result = asyncio.run(client.synthesize(TtsRequest(text="你好啊，朋友")))
                asyncio.run(client.close())
            finally:
                sys.modules.pop("gradio_client", None)

        self.assertIsNotNone(result.audio.bytes_data)
        self.assertEqual(result.audio.format, "wav")
        self.assertEqual(result.provider_info.provider, "fun_cosyvoice3_gradio")
        self.assertEqual(result.provider_info.voice_id, "voice0")
        self.assertEqual(result.provider_info.raw["mode"], "3s极速复刻")
        self.assertIsNotNone(result.timing.provider_latency_ms)
        self.assertEqual(fake_module.client.instances[0].url, "https://example.invalid/gradio/")
        self.assertEqual(fake_module.client.instances[0].httpx_kwargs, {"timeout": 3})
        call = fake_module.client.instances[0].calls[0]
        self.assertEqual(call["api_name"], "/generate_audio")
        self.assertEqual(call["tts_text"], "你好啊，朋友")
        self.assertEqual(call["mode_checkbox_group"], "3s极速复刻")
        self.assertEqual(call["prompt_text"], "你好，小智")
        self.assertEqual(call["prompt_wav_upload"], {"path": str(prompt_wav)})
        self.assertEqual(call["prompt_wav_record"], {"path": str(prompt_wav)})
        self.assertEqual(call["instruct_text"], DEFAULT_INSTRUCT_TEXT)
        self.assertEqual(call["seed"], 0)
        self.assertEqual(call["stream"], "false")

    def test_fun_cosyvoice3_gradio_supports_file_output(self) -> None:
        with tempfile.TemporaryDirectory() as temp_dir:
            root = Path(temp_dir)
            prompt_wav = root / "prompt.wav"
            output_wav = root / "output.wav"
            output_dir = root / "tts_output"
            prompt_wav.write_bytes(_make_wav_bytes(sample_rate=24000, channels=1, frames=24))
            output_wav.write_bytes(_make_wav_bytes(sample_rate=24000, channels=1, frames=240))
            _install_fake_gradio_client(output_wav)
            try:
                client = create_tts_client(
                    TtsClientConfig(
                        provider="fun_cosyvoice3_gradio",
                        url="https://example.invalid/gradio/",
                        default_voice_id="voice0",
                        voices={
                            "voice0": FunCosyVoice3VoicePreset(
                                voice_id="voice0",
                                prompt_wav_path=str(prompt_wav),
                                prompt_text="你好，小智",
                            )
                        },
                    )
                )

                result = asyncio.run(
                    client.synthesize(
                        TtsRequest(
                            text="你好啊，朋友",
                            voice=TtsVoiceConfig(prompt_text="你好，小智，咱们明天去哪里玩？"),
                            output=TtsOutputConfig(mode="file", output_dir=str(output_dir)),
                        )
                    )
                )
                self.assertIsNone(result.audio.bytes_data)
                self.assertIsNotNone(result.audio.path)
                self.assertTrue(Path(result.audio.path or "").is_file())
                self.assertEqual(result.audio.format, "wav")
                asyncio.run(client.close())
            finally:
                sys.modules.pop("gradio_client", None)

    def test_gpt_sovits_api_synthesizes_with_http_args(self) -> None:
        with tempfile.TemporaryDirectory() as temp_dir:
            root = Path(temp_dir)
            output_dir = root / "tts_output"
            audio_bytes = _make_wav_bytes(sample_rate=32000, channels=1, frames=320)
            with _GptSovitsMockServer(audio_bytes) as server:
                client = create_tts_client(
                    TtsClientConfig(
                        provider="gpt_sovits_api",
                        url=server.base_url,
                        gpt_path="GPT_SoVITS/pretrained_models/s1v3.ckpt",
                        sovits_path="GPT_SoVITS/pretrained_models/v2Pro/s2Gv2ProPlus.pth",
                        model_version="v2ProPlus",
                        default_voice_id="voice0",
                        default_text_language="zh",
                        top_k=15,
                        top_p=0.6,
                        temperature=0.7,
                        speed=1.0,
                        cut_punc="",
                        sample_steps=32,
                        if_sr=False,
                        max_queue_size=1,
                        timeout_s=5,
                        voices={
                            "voice0": GptSovitsVoicePreset(
                                voice_id="voice0",
                                refer_wav_path="/mnt/d/voice0_template.wav",
                                prompt_text="你好，小智",
                                prompt_language="zh",
                            )
                        },
                    )
                )

                result = asyncio.run(
                    client.synthesize(
                        TtsRequest(
                            text="后天也一起去动物园玩吧。",
                            voice=TtsVoiceConfig(prompt_text="你好，小智，咋们明天去哪里玩啊。", speed=1.2),
                            output=TtsOutputConfig(mode="file", output_dir=str(output_dir)),
                            trace_id="gpt-sovits-mock",
                        )
                    )
                )
                asyncio.run(client.close())

                self.assertIsNone(result.audio.bytes_data)
                self.assertIsNotNone(result.audio.path)
                self.assertTrue(Path(result.audio.path or "").is_file())
                self.assertEqual(Path(result.audio.path or "").read_bytes(), audio_bytes)
                self.assertEqual(result.audio.format, "wav")

        self.assertEqual(result.provider_info.provider, "gpt_sovits_api")
        self.assertEqual(result.provider_info.model, "v2ProPlus")
        self.assertEqual(result.provider_info.voice_id, "voice0")
        self.assertEqual(result.provider_info.raw["gpt_path"], "GPT_SoVITS/pretrained_models/s1v3.ckpt")
        self.assertEqual(result.provider_info.raw["sovits_path"], "GPT_SoVITS/pretrained_models/v2Pro/s2Gv2ProPlus.pth")
        self.assertEqual(server.paths, ["/"])
        payload = server.payloads[0]
        self.assertEqual(payload["refer_wav_path"], "/mnt/d/voice0_template.wav")
        self.assertEqual(payload["prompt_text"], "你好，小智，咋们明天去哪里玩啊。")
        self.assertEqual(payload["prompt_language"], "zh")
        self.assertEqual(payload["text"], "后天也一起去动物园玩吧。")
        self.assertEqual(payload["text_language"], "zh")
        self.assertEqual(payload["top_k"], 15)
        self.assertEqual(payload["top_p"], 0.6)
        self.assertEqual(payload["temperature"], 0.7)
        self.assertEqual(payload["speed"], 1.2)
        self.assertEqual(payload["cut_punc"], "")
        self.assertEqual(payload["sample_steps"], 32)
        self.assertEqual(payload["if_sr"], False)
        self.assertEqual(payload["inp_refs"], [])

    def test_gpt_sovits_api_rejects_json_error_response(self) -> None:
        with _GptSovitsMockServer(b"", status=400, json_payload={"code": 400, "message": "未指定参考音频且接口无预设"}) as server:
            client = create_tts_client(
                TtsClientConfig(
                    provider="gpt_sovits_api",
                    url=server.base_url,
                    default_voice_id="voice0",
                    voices={
                        "voice0": GptSovitsVoicePreset(
                            voice_id="voice0",
                            refer_wav_path="/mnt/d/voice0_template.wav",
                            prompt_text="你好，小智",
                        )
                    },
                )
            )

            with self.assertRaises(Exception) as caught:
                asyncio.run(client.synthesize(TtsRequest(text="你好，小智")))
            asyncio.run(client.close())

        self.assertIn("未指定参考音频且接口无预设", str(caught.exception))

    def test_voxcpm2_mcp_synthesizes_audio_clone_args(self) -> None:
        with tempfile.TemporaryDirectory() as temp_dir:
            root = Path(temp_dir)
            reference_wav = root / "reference.wav"
            reference_wav.write_bytes(_make_wav_bytes(sample_rate=24000, channels=1, frames=24))
            with _VoxCpm2MockServer(_make_wav_bytes(sample_rate=24000, channels=1, frames=240)) as server:
                client = create_tts_client(
                    TtsClientConfig(
                        provider="voxcpm2",
                        url=server.base_url,
                        default_voice_id="voice0",
                        max_queue_size=1,
                        timeout_s=5,
                        voices={
                            "voice0": VoxCpm2VoicePreset(
                                voice_id="voice0",
                                reference_wav_path=str(reference_wav),
                                prompt_text="你好，小智",
                            )
                        },
                    )
                )

                result = asyncio.run(
                    client.synthesize(
                        TtsRequest(
                            text="咋们明天去哪里玩啊",
                            voice=TtsVoiceConfig(prompt_text="你好，小智，咋们明天去哪里玩啊"),
                            trace_id="voxcpm2-mock",
                        )
                    )
                )
                asyncio.run(client.close())

        self.assertIsNotNone(result.audio.bytes_data)
        self.assertEqual(result.audio.format, "wav")
        self.assertEqual(result.provider_info.provider, "voxcpm2")
        self.assertEqual(result.provider_info.voice_id, "voice0")
        self.assertEqual(result.provider_info.raw["mcp_tool_name"], "generate_tts_audio")
        methods = [payload["method"] for payload in server.payloads]
        self.assertEqual(methods, ["initialize", "tools/call"])
        tool_call = server.payloads[1]
        self.assertEqual(tool_call["params"]["name"], "generate_tts_audio")
        args = tool_call["params"]["arguments"]
        self.assertEqual(args["text_input"], "咋们明天去哪里玩啊")
        self.assertEqual(args["control_instruction"], "")
        self.assertEqual(args["use_prompt_text"], False)
        self.assertEqual(args["prompt_text_input"], "你好，小智，咋们明天去哪里玩啊")
        self.assertEqual(args["cfg_value_input"], 1.0)
        self.assertEqual(args["do_normalize"], True)
        self.assertEqual(args["denoise"], False)
        self.assertTrue(str(args["reference_wav_path_input"]).startswith(server.base_url + "/gradio_api/file="))
        self.assertEqual(len(server.uploads), 1)

    def test_voxcpm2_mcp_supports_file_output(self) -> None:
        with tempfile.TemporaryDirectory() as temp_dir:
            root = Path(temp_dir)
            reference_wav = root / "reference.wav"
            output_dir = root / "tts_output"
            reference_wav.write_bytes(_make_wav_bytes(sample_rate=24000, channels=1, frames=24))
            with _VoxCpm2MockServer(_make_wav_bytes(sample_rate=24000, channels=1, frames=240)) as server:
                client = create_tts_client(
                    TtsClientConfig(
                        provider="modelscope-voxcpm2-demo",
                        url=server.base_url,
                        default_voice_id="voice0",
                        voices={
                            "voice0": VoxCpm2VoicePreset(
                                voice_id="voice0",
                                reference_wav_path=str(reference_wav),
                                prompt_text="你好，小智",
                            )
                        },
                    )
                )

                result = asyncio.run(
                    client.synthesize(
                        TtsRequest(
                            text="你好，小智",
                            output=TtsOutputConfig(mode="file", output_dir=str(output_dir)),
                        )
                    )
                )
                self.assertIsNone(result.audio.bytes_data)
                self.assertIsNotNone(result.audio.path)
                self.assertTrue(Path(result.audio.path or "").is_file())
                self.assertEqual(result.audio.format, "wav")
                asyncio.run(client.close())


def _install_fake_gradio_client(output_wav: Path) -> types.SimpleNamespace:
    fake_module = types.SimpleNamespace()

    class FakeClient:
        instances: list[FakeClient] = []

        def __init__(self, url: str, httpx_kwargs: dict[str, object]) -> None:
            self.url = url
            self.httpx_kwargs = httpx_kwargs
            self.calls: list[dict[str, object]] = []
            self.instances.append(self)

        def predict(self, **kwargs: object) -> str:
            self.calls.append(kwargs)
            return str(output_wav)

    def fake_handle_file(path: str) -> dict[str, str]:
        return {"path": path}

    fake_module.Client = FakeClient
    fake_module.handle_file = fake_handle_file
    fake_module.client = FakeClient
    sys.modules["gradio_client"] = fake_module
    return fake_module


class _GptSovitsMockServer:
    def __init__(self, audio_bytes: bytes, *, status: int = 200, json_payload: dict[str, Any] | None = None) -> None:
        self.audio_bytes = audio_bytes
        self.status = status
        self.json_payload = json_payload
        self.payloads: list[dict[str, Any]] = []
        self.paths: list[str] = []
        self._server: ThreadingHTTPServer | None = None

    @property
    def base_url(self) -> str:
        assert self._server is not None
        host, port = self._server.server_address
        return f"http://{host}:{port}"

    def __enter__(self) -> _GptSovitsMockServer:
        owner = self

        class Handler(BaseHTTPRequestHandler):
            def do_POST(self) -> None:
                owner.paths.append(self.path)
                length = int(self.headers.get("Content-Length", "0"))
                body = self.rfile.read(length)
                if self.path != "/":
                    self.send_error(404)
                    return
                owner.payloads.append(json.loads(body.decode("utf-8")))
                if owner.json_payload is not None:
                    data = json.dumps(owner.json_payload, ensure_ascii=False).encode("utf-8")
                    self.send_response(owner.status)
                    self.send_header("Content-Type", "application/json")
                    self.send_header("Content-Length", str(len(data)))
                    self.end_headers()
                    self.wfile.write(data)
                    return
                self.send_response(owner.status)
                self.send_header("Content-Type", "audio/wav")
                self.send_header("Content-Length", str(len(owner.audio_bytes)))
                self.end_headers()
                self.wfile.write(owner.audio_bytes)

            def do_GET(self) -> None:
                owner.paths.append(self.path)
                self.send_error(404)

            def log_message(self, _format: str, *_args: object) -> None:
                return

        self._server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        self._thread = __import__("threading").Thread(target=self._server.serve_forever, daemon=True)
        self._thread.start()
        return self

    def __exit__(self, _exc_type: object, _exc: object, _tb: object) -> None:
        assert self._server is not None
        self._server.shutdown()
        self._server.server_close()


class _VoxCpm2MockServer:
    def __init__(self, audio_bytes: bytes) -> None:
        self.audio_bytes = audio_bytes
        self.payloads: list[dict[str, Any]] = []
        self.uploads: list[bytes] = []
        self._server: ThreadingHTTPServer | None = None

    @property
    def base_url(self) -> str:
        assert self._server is not None
        host, port = self._server.server_address
        return f"http://{host}:{port}"

    def __enter__(self) -> _VoxCpm2MockServer:
        owner = self

        class Handler(BaseHTTPRequestHandler):
            def do_POST(self) -> None:
                length = int(self.headers.get("Content-Length", "0"))
                body = self.rfile.read(length)
                if self.path == "/gradio_api/upload":
                    owner.uploads.append(body)
                    self._json(["/tmp/uploaded_prompt.wav"])
                    return
                if self.path == "/gradio_api/mcp/":
                    payload = json.loads(body.decode("utf-8"))
                    owner.payloads.append(payload)
                    if payload.get("method") == "initialize":
                        self._sse({"jsonrpc": "2.0", "id": payload["id"], "result": {"protocolVersion": "2024-11-05"}})
                        return
                    self._sse(
                        {
                            "jsonrpc": "2.0",
                            "id": payload["id"],
                            "result": {
                                "content": [
                                    {"type": "text", "text": owner.base_url + "/gradio_api/file=audio.wav"}
                                ]
                            },
                        }
                    )
                    return
                self.send_error(404)

            def do_GET(self) -> None:
                if self.path == "/gradio_api/file=audio.wav":
                    self.send_response(200)
                    self.send_header("Content-Type", "audio/wav")
                    self.send_header("Content-Length", str(len(owner.audio_bytes)))
                    self.end_headers()
                    self.wfile.write(owner.audio_bytes)
                    return
                self.send_error(404)

            def log_message(self, _format: str, *_args: object) -> None:
                return

            def _json(self, payload: object) -> None:
                data = json.dumps(payload, ensure_ascii=False).encode("utf-8")
                self.send_response(200)
                self.send_header("Content-Type", "application/json")
                self.send_header("Content-Length", str(len(data)))
                self.end_headers()
                self.wfile.write(data)

            def _sse(self, payload: object) -> None:
                data = ("data: " + json.dumps(payload, ensure_ascii=False) + "\n\n").encode("utf-8")
                self.send_response(200)
                self.send_header("Content-Type", "text/event-stream")
                self.send_header("Content-Length", str(len(data)))
                self.end_headers()
                self.wfile.write(data)

        self._server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        self._thread = __import__("threading").Thread(target=self._server.serve_forever, daemon=True)
        self._thread.start()
        return self

    def __exit__(self, _exc_type: object, _exc: object, _tb: object) -> None:
        assert self._server is not None
        self._server.shutdown()
        self._server.server_close()


def _make_wav_bytes(*, sample_rate: int, channels: int, frames: int) -> bytes:
    sample = (1000).to_bytes(2, byteorder="little", signed=True)
    pcm = sample * frames * channels
    buffer = io.BytesIO()
    with wave.open(buffer, "wb") as wav_file:
        wav_file.setnchannels(channels)
        wav_file.setsampwidth(2)
        wav_file.setframerate(sample_rate)
        wav_file.writeframes(pcm)
    return buffer.getvalue()
