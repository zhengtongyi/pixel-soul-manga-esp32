from __future__ import annotations

import argparse
import asyncio
import hashlib
import json
import logging
import sys
import time
from collections.abc import AsyncIterator
from pathlib import Path

PROJECT_ROOT = Path(__file__).resolve().parents[2]
if str(PROJECT_ROOT) not in sys.path:
    sys.path.insert(0, str(PROJECT_ROOT))

from cloud_new.app.factory import create_gateway, create_gateway_from_config_files
from cloud_new.app.server import run_server
from cloud_new.clients.agent_client.config import load_agent_client_config
from cloud_new.clients.agent_client import (
    AgentProviderInfo,
    AgentRequest,
    AgentResult,
    AgentStreamEvent,
    AgentTiming,
)
from cloud_new.clients.asr_client.config import load_asr_client_config
from cloud_new.clients.asr_client import (
    ASR_PARSE_ERROR,
    AsrProviderError,
    AsrProviderInfo,
    AsrRequest,
    AsrResult,
    AsrTiming,
)
from cloud_new.clients.tts_client.config import load_tts_client_config
from cloud_new.clients.tts_client import (
    TtsAudioRef,
    TtsProviderInfo,
    TtsRequest,
    TtsResult,
    TtsTiming,
)


LOG = logging.getLogger("ws_client_smoke_server")
DEFAULT_WAV_DIR = Path(__file__).resolve().parents[1] / "tests" / "wav"


class ManifestAsrClient:
    provider = "smoke_manifest"

    def __init__(self, wav_dir: Path) -> None:
        manifest_path = wav_dir / "pre_agent_router_cases.json"
        cases = json.loads(manifest_path.read_text(encoding="utf-8"))
        self._texts_by_sha256: dict[str, str] = {}
        for filename, payload in cases.items():
            audio_path = wav_dir / filename
            if not audio_path.exists():
                continue
            digest = hashlib.sha256(audio_path.read_bytes()).hexdigest()
            self._texts_by_sha256[digest] = str(payload["text"])
        LOG.info("loaded %d ASR manifest audio cases", len(self._texts_by_sha256))

    async def transcribe(self, request: AsrRequest) -> AsrResult:
        audio = request.audio_bytes or b""
        digest = hashlib.sha256(audio).hexdigest()
        text = self._texts_by_sha256.get(digest)
        if text is None:
            raise AsrProviderError(
                ASR_PARSE_ERROR,
                f"smoke audio hash not found: bytes={len(audio)} sha256={digest[:12]}",
                provider=self.provider,
            )

        now = _now_ms()
        LOG.info("ASR matched manifest text=%s bytes=%d", text, len(audio))
        return AsrResult(
            transcript=text,
            segments=[],
            confidence=1.0,
            timing=AsrTiming(started_at_ms=now, ended_at_ms=now, latency_ms=0),
            provider_info=AsrProviderInfo(provider=self.provider),
        )


class SmokeAgentClient:
    provider = "smoke_agent"

    async def run(self, request: AgentRequest) -> AgentResult:
        now = _now_ms()
        return AgentResult(
            reply_text=self._reply_text(request),
            status="completed",
            artifacts=[],
            timing=AgentTiming(started_at_ms=now, ended_at_ms=now, latency_ms=0),
            provider_info=AgentProviderInfo(provider=self.provider),
        )

    async def stream(self, request: AgentRequest) -> AsyncIterator[AgentStreamEvent]:
        text = self._reply_text(request)
        LOG.info("Agent reply text=%s", text)
        yield AgentStreamEvent(event_type="delta", delta=text)
        yield AgentStreamEvent(event_type="done", full_text=text)

    async def close(self, *, drain: bool = True, timeout_s: float = 10.0) -> None:
        return None

    def _reply_text(self, request: AgentRequest) -> str:
        user_text = request.user_text.strip()
        if user_text.startswith("用户已唤醒"):
            return "你好，我在。"
        return f"收到，{user_text}。"


class SmokeTtsClient:
    provider = "smoke_tts_wav"

    def __init__(self, wav_path: Path) -> None:
        self._wav_path = wav_path
        self._wav_bytes = wav_path.read_bytes()

    async def synthesize(self, request: TtsRequest) -> TtsResult:
        now = _now_ms()
        LOG.info("TTS fixture=%s text=%s", self._wav_path.name, request.text)
        return TtsResult(
            audio=TtsAudioRef(bytes_data=self._wav_bytes, format="wav", mime_type="audio/wav"),
            timing=TtsTiming(started_at_ms=now, ended_at_ms=now, latency_ms=0),
            provider_info=TtsProviderInfo(provider=self.provider),
        )

    async def close(self, *, drain: bool = True, timeout_s: float = 10.0) -> None:
        return None


def _now_ms() -> int:
    return int(time.time() * 1000)


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description="Run cloud_new server for ESP32 ws_client smoke.")
    parser.add_argument("--mode", choices=("fake", "real"), default="fake")
    parser.add_argument("--host", default="0.0.0.0")
    parser.add_argument("--port", type=int, default=8765)
    parser.add_argument("--wav-dir", type=Path, default=DEFAULT_WAV_DIR)
    parser.add_argument("--tts-wav", default="audio_t1.wav")
    parser.add_argument("--idle-timeout-s", type=float, default=120.0)
    parser.add_argument("--asr-config", type=Path)
    parser.add_argument("--agent-config", type=Path)
    parser.add_argument("--tts-config", type=Path)
    return parser.parse_args()


def create_fake_smoke_gateway(args: argparse.Namespace):
    wav_dir = args.wav_dir.resolve()
    tts_wav = wav_dir / args.tts_wav
    if not tts_wav.exists():
        raise FileNotFoundError(f"TTS fixture not found: {tts_wav}")

    LOG.info("fake providers: asr=smoke_manifest agent=smoke_agent tts=smoke_tts_wav wav_dir=%s", wav_dir)
    return create_gateway(
        asr_client=ManifestAsrClient(wav_dir),
        agent_client=SmokeAgentClient(),
        tts_client=SmokeTtsClient(tts_wav),
        idle_timeout_s=args.idle_timeout_s,
    )


def create_real_smoke_gateway(args: argparse.Namespace):
    asr_config = load_asr_client_config(args.asr_config)
    agent_config = load_agent_client_config(args.agent_config)
    tts_config = load_tts_client_config(args.tts_config)

    LOG.info(
        "real providers: asr=%s model=%s model_path=%s agent=%s model=%s url=%s tts=%s url=%s voice=%s",
        asr_config.provider,
        asr_config.model,
        asr_config.model_path,
        agent_config.provider,
        agent_config.model,
        agent_config.url,
        tts_config.provider,
        tts_config.url,
        tts_config.default_voice_id,
    )

    gateway = create_gateway_from_config_files(
        asr_config_path=args.asr_config,
        agent_config_path=args.agent_config,
        tts_config_path=args.tts_config,
        idle_timeout_s=args.idle_timeout_s,
    )
    return gateway


def main() -> None:
    args = parse_args()
    logging.basicConfig(level=logging.INFO, format="%(asctime)s %(levelname)s %(name)s: %(message)s")

    if args.mode == "real":
        LOG.info("real mode expects dependencies to be started by cloud_new/scripts/start_cloud_new.sh or provider scripts")
        gateway = create_real_smoke_gateway(args)
    else:
        gateway = create_fake_smoke_gateway(args)

    LOG.info("ws_client smoke server listening on %s:%d mode=%s", args.host, args.port, args.mode)
    asyncio.run(run_server(gateway, host=args.host, port=args.port))


if __name__ == "__main__":
    main()
