from __future__ import annotations

from dataclasses import dataclass
from typing import Protocol

from cloud_new.app.device_session import DeviceAudioConfig, DeviceAudioStreamConfig, DeviceSession


_INPUT_AUDIO_FORMATS = {"pcm_s16le", "wav"}
_OUTPUT_AUDIO_FORMATS = {"pcm_s16le"}
_SAMPLE_RATES = {16000, 24000, 48000}
_CHANNELS = {1}
_BITS_PER_SAMPLE = {16}
_MIN_GAIN_DB = -24
_MAX_GAIN_DB = 24


class GatewayWebSocket(Protocol):
    """Gateway 入口使用的最小 WebSocket 能力；具体框架由外层适配。"""

    async def recv_json(self, timeout_s: float | None = None) -> object: ...

    async def recv_binary(self) -> bytes: ...

    async def send_json(self, payload: dict[str, object]) -> None: ...

    async def send_binary(self, payload: bytes) -> None: ...

    async def close(self) -> None: ...


class DeviceSessionFactory(Protocol):
    def __call__(
        self,
        *,
        device_id: str,
        transport: GatewayWebSocket,
        audio_config: DeviceAudioConfig,
        idle_timeout_s: float | None,
    ) -> DeviceSession: ...


@dataclass(frozen=True)
class _ConnectInfo:
    payload: dict[str, object]
    device_id: str
    audio_config: DeviceAudioConfig


class Gateway:
    """Cloud 设备入口：只处理 connect，随后把连接交给 DeviceSession。"""

    def __init__(self, *, device_session_factory: DeviceSessionFactory, idle_timeout_s: float | None = None) -> None:
        self._device_session_factory = device_session_factory
        self._idle_timeout_s = idle_timeout_s
        self.sessions: dict[str, DeviceSession] = {}

    async def handle_device_ws(self, ws: GatewayWebSocket) -> None:
        """接收一个新连接；普通业务消息不在 Gateway 层处理。"""
        session: DeviceSession | None = None
        try:
            # 阶段 1：只读取第一条 connect，校验失败直接关闭连接。
            connect = await self._read_connect(ws)
            if connect is None:
                return

            # 阶段 2：先创建新 session；创建失败时保留旧连接继续服务。
            try:
                session = self._device_session_factory(
                    device_id=connect.device_id,
                    transport=ws,
                    audio_config=connect.audio_config,
                    idle_timeout_s=self._idle_timeout_s,
                )
            except Exception as exc:
                await _send_gateway_error(ws, "session_create_failed", str(exc))
                return

            # 阶段 3：新 session 可用后，再关闭并替换同 device_id 旧连接。
            old_session = self.sessions.get(connect.device_id)
            if old_session is not None:
                await old_session.close(reason="session_replaced")
            self.sessions[connect.device_id] = session

            # 阶段 4：DeviceSession 接管连接，Gateway 等待其自然结束。
            await session.run(connect.payload)
        finally:
            if session is None:
                await ws.close()
                return
            if self.sessions.get(session.device_id) is session:
                self.sessions.pop(session.device_id, None)

    async def _read_connect(self, ws: GatewayWebSocket) -> _ConnectInfo | None:
        try:
            payload = await ws.recv_json()
            connect = _parse_connect(payload)
        except (EOFError, ConnectionError):
            await _send_gateway_error(ws, "invalid_connect", "connect message is required")
            return None
        except ValueError as exc:
            await _send_gateway_error(ws, "invalid_connect", str(exc))
            return None
        return connect


def _parse_connect(payload: object) -> _ConnectInfo:
    if not isinstance(payload, dict):
        raise ValueError("first message must be a JSON object")
    if payload.get("type") != "connect":
        raise ValueError("first message must be connect")

    device_id = _required_device_id(payload)
    input_audio_config = _parse_stream_config(
        payload.get("input_audio_config"),
        allowed_formats=_INPUT_AUDIO_FORMATS,
        payload_name="input_audio_config",
    )
    output_audio_config = _parse_stream_config(
        payload.get("output_audio_config"),
        allowed_formats=_OUTPUT_AUDIO_FORMATS,
        payload_name="output_audio_config",
    )
    audio_config = DeviceAudioConfig(input=input_audio_config, output=output_audio_config)
    return _ConnectInfo(payload=payload, device_id=device_id, audio_config=audio_config)


def _parse_stream_config(payload: object, *, allowed_formats: set[str], payload_name: str) -> DeviceAudioStreamConfig:
    if not isinstance(payload, dict):
        raise ValueError(f"{payload_name} must be a JSON object")

    audio_format = _required_str(payload, "format")
    if audio_format not in allowed_formats:
        raise ValueError(f"{payload_name}.format is not supported")

    return DeviceAudioStreamConfig(
        format=audio_format,
        sample_rate=_required_int_in(payload, "sample_rate", _SAMPLE_RATES),
        channels=_required_int_in(payload, "channels", _CHANNELS),
        bits_per_sample=_required_int_in(payload, "bits_per_sample", _BITS_PER_SAMPLE),
        gain_db=_optional_int_range(payload, "gain_db", _MIN_GAIN_DB, _MAX_GAIN_DB, default=0),
    )


def _required_device_id(payload: dict[object, object]) -> str:
    device_id = _required_str(payload, "device_id")
    if not _is_device_mac_id(device_id):
        raise ValueError("device_id must match device_aabbccddeeff")
    return device_id


def _is_device_mac_id(value: str) -> bool:
    prefix = "device_"
    if not value.startswith(prefix):
        return False
    mac = value[len(prefix) :]
    return len(mac) == 12 and all(char in "0123456789abcdef" for char in mac)


def _required_str(payload: dict[object, object], name: str) -> str:
    value = payload.get(name)
    if not isinstance(value, str) or not value:
        raise ValueError(f"{name} must be a non-empty string")
    return value


def _required_int_in(payload: dict[object, object], name: str, allowed_values: set[int]) -> int:
    value = payload.get(name)
    if type(value) is not int or value not in allowed_values:
        allowed = "/".join(str(item) for item in sorted(allowed_values))
        raise ValueError(f"{name} must be one of {allowed}")
    return value


def _optional_int_range(payload: dict[object, object], name: str, min_value: int, max_value: int, *, default: int) -> int:
    value = payload.get(name, default)
    if type(value) is not int or value < min_value or value > max_value:
        raise ValueError(f"{name} must be an integer from {min_value} to {max_value}")
    return value


async def _send_gateway_error(ws: GatewayWebSocket, code: str, message: str) -> None:
    await ws.send_json({"type": "error", "code": code, "message": message})
