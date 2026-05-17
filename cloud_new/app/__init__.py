from importlib import import_module

from cloud_new.app.device_session import DeviceAudioConfig, DeviceAudioStreamConfig, DeviceSession, DeviceWebSocketTransport
from cloud_new.app.factory import create_device_session_factory, create_gateway, create_gateway_from_config_files
from cloud_new.app.gateway import Gateway, GatewayWebSocket

_SERVER_EXPORTS = {"WebSocketTransport", "main", "run_server"}

__all__ = [
    "DeviceAudioConfig",
    "DeviceAudioStreamConfig",
    "DeviceSession",
    "DeviceWebSocketTransport",
    "Gateway",
    "GatewayWebSocket",
    "WebSocketTransport",
    "create_device_session_factory",
    "create_gateway",
    "create_gateway_from_config_files",
    "main",
    "run_server",
]


def __getattr__(name: str) -> object:
    # server 作为 `python -m` 入口运行时，避免包初始化阶段提前导入自身。
    if name in _SERVER_EXPORTS:
        return getattr(import_module("cloud_new.app.server"), name)
    raise AttributeError(f"module {__name__!r} has no attribute {name!r}")
