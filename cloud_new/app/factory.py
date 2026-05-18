from __future__ import annotations

from dataclasses import replace
from pathlib import Path

from cloud_new.app.device_session import DeviceAudioConfig, DeviceSession, DeviceWebSocketTransport
from cloud_new.app.gateway import DeviceSessionFactory, Gateway
from cloud_new.clients.agent_client import AgentClient, create_agent_client_from_config_file
from cloud_new.clients.asr_client import AsrClient, create_asr_client_from_config_file
from cloud_new.clients.tts_client import TtsClient, create_tts_client_from_config_file
from cloud_new.pipeline import VoicePipeline, VoicePipelineConfig


def create_device_session_factory(
    *,
    asr_client: AsrClient,
    agent_client: AgentClient,
    tts_client: TtsClient,
    pipeline_config: VoicePipelineConfig | None = None,
) -> DeviceSessionFactory:
    """创建 Gateway 需要的 session factory；每个设备连接独立 VoicePipeline。"""

    def factory(
        *,
        device_id: str,
        transport: DeviceWebSocketTransport,
        audio_config: DeviceAudioConfig,
        idle_timeout_s: float | None,
    ) -> DeviceSession:
        # provider client 复用，pipeline cancel 状态按 DeviceSession 隔离。
        pipeline = VoicePipeline(
            asr_client=asr_client,
            agent_client=agent_client,
            tts_client=tts_client,
            config=_pipeline_config_for_audio(pipeline_config, audio_config),
        )
        return DeviceSession(
            device_id=device_id,
            pipeline=pipeline,
            transport=transport,
            audio_config=audio_config,
            idle_timeout_s=idle_timeout_s,
        )

    return factory


def _pipeline_config_for_audio(
    pipeline_config: VoicePipelineConfig | None,
    audio_config: DeviceAudioConfig,
) -> VoicePipelineConfig:
    base_config = pipeline_config or VoicePipelineConfig()
    return replace(
        base_config,
        target_audio_format=audio_config.output.format,
        target_sample_rate=audio_config.output.sample_rate,
        target_channels=audio_config.output.channels,
        target_gain_db=audio_config.output.gain_db,
    )


def create_gateway(
    *,
    asr_client: AsrClient,
    agent_client: AgentClient,
    tts_client: TtsClient,
    pipeline_config: VoicePipelineConfig | None = None,
    idle_timeout_s: float | None = None,
) -> Gateway:
    return Gateway(
        device_session_factory=create_device_session_factory(
            asr_client=asr_client,
            agent_client=agent_client,
            tts_client=tts_client,
            pipeline_config=pipeline_config,
        ),
        idle_timeout_s=idle_timeout_s,
    )


def create_gateway_from_config_files(
    *,
    asr_config_path: str | Path | None = None,
    agent_config_path: str | Path | None = None,
    tts_config_path: str | Path | None = None,
    pipeline_config: VoicePipelineConfig | None = None,
    idle_timeout_s: float | None = None,
) -> Gateway:
    return create_gateway(
        asr_client=create_asr_client_from_config_file(asr_config_path),
        agent_client=create_agent_client_from_config_file(agent_config_path),
        tts_client=create_tts_client_from_config_file(tts_config_path),
        pipeline_config=pipeline_config,
        idle_timeout_s=idle_timeout_s,
    )
