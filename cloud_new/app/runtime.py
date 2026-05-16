from __future__ import annotations

import os
import socket
import subprocess
import time
from dataclasses import dataclass
from pathlib import Path
from urllib.parse import urlparse

from cloud_new.clients.agent_client.config import load_agent_client_config
from cloud_new.clients.agent_client.factory import AgentClientConfig
from cloud_new.clients.tts_client.config import load_tts_client_config
from cloud_new.clients.tts_client.factory import TtsClientConfig


AUTO_START_DEPS_ENV = "PIXEL_SOUL_APP_AUTO_START_DEPS"
LOCAL_HOSTS = {"127.0.0.1", "localhost", "::1", "0.0.0.0"}
START_WAIT_TIMEOUT_S = 30.0
START_WAIT_INTERVAL_S = 1.0


class RuntimeDependencyError(RuntimeError):
    pass


@dataclass(frozen=True)
class RuntimeDependency:
    name: str
    host: str
    port: int
    start_script: Path
    stop_script: Path
    env: dict[str, str]


@dataclass(frozen=True)
class RuntimeDependencyStatus:
    name: str
    host: str
    port: int
    ready: bool


@dataclass
class RuntimeDependencyManager:
    """记录本次 app 运行中自动拉起的外部依赖；退出时只回收自己启动的服务。"""

    statuses: list[RuntimeDependencyStatus]
    started_dependencies: list[RuntimeDependency]

    def close(self) -> None:
        """按相反顺序停止本次自动拉起的服务，避免测试/开发进程占资源。"""
        for dependency in reversed(self.started_dependencies):
            _run_stop_script(dependency)


def ensure_runtime_dependencies(
    *,
    agent_config_path: str | Path | None = None,
    tts_config_path: str | Path | None = None,
    auto_start: bool | None = None,
) -> list[RuntimeDependencyStatus]:
    """检查 app 依赖的本地外部服务；开发环境可按 env 自动拉起。"""
    return prepare_runtime_dependencies(
        agent_config_path=agent_config_path,
        tts_config_path=tts_config_path,
        auto_start=auto_start,
    ).statuses


def prepare_runtime_dependencies(
    *,
    agent_config_path: str | Path | None = None,
    tts_config_path: str | Path | None = None,
    auto_start: bool | None = None,
) -> RuntimeDependencyManager:
    """检查并可选拉起依赖；返回可在 app 退出时回收的句柄。"""

    auto_start = _auto_start_enabled() if auto_start is None else auto_start
    dependencies = runtime_dependencies(
        agent_config=load_agent_client_config(agent_config_path),
        tts_config=load_tts_client_config(tts_config_path),
    )

    statuses: list[RuntimeDependencyStatus] = []
    started_dependencies: list[RuntimeDependency] = []
    for dependency in dependencies:
        # 阶段 1：先做快速端口检查，已运行则不触碰外部进程。
        if _is_port_open(dependency.host, dependency.port):
            statuses.append(_status(dependency, ready=True))
            continue

        # 阶段 2：只有显式允许时才调用启动脚本，避免 app 偷偷改运行环境。
        if auto_start:
            _run_start_script(dependency)
            ready = _wait_for_dependency(dependency)
            statuses.append(_status(dependency, ready=ready))
            if ready:
                started_dependencies.append(dependency)
                continue

        raise RuntimeDependencyError(
            f"{dependency.name} is not ready at {dependency.host}:{dependency.port}; "
            f"start it or set {AUTO_START_DEPS_ENV}=1"
        )

    return RuntimeDependencyManager(statuses=statuses, started_dependencies=started_dependencies)


def runtime_dependencies(*, agent_config: AgentClientConfig, tts_config: TtsClientConfig) -> list[RuntimeDependency]:
    dependencies: list[RuntimeDependency] = []
    agent_dependency = _agent_dependency(agent_config)
    tts_dependency = _tts_dependency(tts_config)
    if agent_dependency is not None:
        dependencies.append(agent_dependency)
    if tts_dependency is not None:
        dependencies.append(tts_dependency)
    return dependencies


def _agent_dependency(config: AgentClientConfig) -> RuntimeDependency | None:
    provider = config.provider.strip().lower()
    if provider not in {"openai_chat", "openai-chat", "hermes", "hermes_openai_chat", "hermes-openai-chat"}:
        return None

    host, url_port = _host_port_from_url(config.url)
    port = config.hermes_port or url_port or 8645
    if not _is_local_host(host):
        return None

    return RuntimeDependency(
        name="hermes_gateway",
        host=_connect_host(host),
        port=port,
        start_script=_scripts_dir() / "start_hermes_gateway.sh",
        stop_script=_scripts_dir() / "stop_hermes_gateway.sh",
        env=_drop_none_env(
            {
                "HERMES_GATEWAY_HOST": _connect_host(host),
                "HERMES_GATEWAY_PORT": str(port),
                "HERMES_PROFILE": config.hermes_profile,
            }
        ),
    )


def _tts_dependency(config: TtsClientConfig) -> RuntimeDependency | None:
    provider = config.provider.strip().lower()
    if provider not in {"gpt_sovits_api", "gpt-sovits-api", "gpt_sovits", "gpt-sovits"}:
        return None

    host, port = _host_port_from_url(config.url)
    port = port or 9880
    if not _is_local_host(host):
        return None

    return RuntimeDependency(
        name="gpt_sovits_api",
        host=_connect_host(host),
        port=port,
        start_script=_scripts_dir() / "start_gpt_sovits_api.sh",
        stop_script=_scripts_dir() / "stop_gpt_sovits_api.sh",
        env={"GPT_SOVITS_HOST": _connect_host(host), "GPT_SOVITS_PORT": str(port)},
    )


def _host_port_from_url(url: str | None) -> tuple[str, int | None]:
    parsed = urlparse(url or "")
    return parsed.hostname or "127.0.0.1", parsed.port


def _is_local_host(host: str) -> bool:
    return host.lower() in LOCAL_HOSTS


def _connect_host(host: str) -> str:
    return "127.0.0.1" if host == "0.0.0.0" else host


def _is_port_open(host: str, port: int, *, timeout_s: float = 0.5) -> bool:
    try:
        with socket.create_connection((host, port), timeout=timeout_s):
            return True
    except OSError:
        return False


def _run_start_script(dependency: RuntimeDependency) -> None:
    if not dependency.start_script.is_file():
        raise RuntimeDependencyError(f"{dependency.name} start script not found: {dependency.start_script}")

    env = os.environ.copy()
    env.update(dependency.env)
    result = subprocess.run(["bash", str(dependency.start_script)], env=env, capture_output=True, text=True)
    if result.returncode != 0:
        raise RuntimeDependencyError(
            f"{dependency.name} start script failed: {dependency.start_script}\n{result.stderr.strip()}"
        )


def _wait_for_dependency(dependency: RuntimeDependency) -> bool:
    deadline = time.monotonic() + START_WAIT_TIMEOUT_S
    while True:
        if _is_port_open(dependency.host, dependency.port):
            return True
        if time.monotonic() >= deadline:
            return False
        time.sleep(START_WAIT_INTERVAL_S)


def _run_stop_script(dependency: RuntimeDependency) -> None:
    if not dependency.stop_script.is_file():
        raise RuntimeDependencyError(f"{dependency.name} stop script not found: {dependency.stop_script}")

    env = os.environ.copy()
    env.update(dependency.env)
    result = subprocess.run(["bash", str(dependency.stop_script)], env=env, capture_output=True, text=True)
    if result.returncode != 0:
        raise RuntimeDependencyError(
            f"{dependency.name} stop script failed: {dependency.stop_script}\n{result.stderr.strip()}"
        )


def _status(dependency: RuntimeDependency, *, ready: bool) -> RuntimeDependencyStatus:
    return RuntimeDependencyStatus(
        name=dependency.name,
        host=dependency.host,
        port=dependency.port,
        ready=ready,
    )


def _auto_start_enabled() -> bool:
    return os.environ.get(AUTO_START_DEPS_ENV) == "1"


def _scripts_dir() -> Path:
    return Path(__file__).resolve().parents[1] / "scripts"


def _drop_none_env(payload: dict[str, str | None]) -> dict[str, str]:
    return {key: value for key, value in payload.items() if value is not None and value != ""}
