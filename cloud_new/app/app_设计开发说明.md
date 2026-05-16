# app 层设计开发说明

本文描述 `cloud_new/app` 的最小实现。app 层包含真实 WebSocket server 入口、连接入口、设备连接 owner、对象组装和设备协议封装。

## 1. 文件边界

```text
cloud_new/app/
  __init__.py
  server.py
  runtime.py
  factory.py
  gateway.py
  device_session.py
  app_业务需求.md
  app_设计开发说明.md
```

职责边界：

1. `server.py` 只做真实 WebSocket server 入口和 frame 适配。
2. `runtime.py` 只做真实 server 启动前的本地依赖检查和可选脚本启动。
3. `gateway.py` 只做入口握手，代码应保持短小。
4. `device_session.py` 拥有单设备连接，处理 `connect_ack / hello / audio / cancel / end`。
5. `factory.py` 只负责把 provider clients、`VoicePipeline`、`DeviceSession`、`Gateway` 串起来。
6. `__init__.py` 暴露 app 层对外 API。

MVP 不新增：

- `device_registry.py`
- `session_registry.py`
- Gateway 输出 buffer
- CSV 设备记忆
- app 层配置系统

运行真实 server 需要安装：

```bash
python3 -m pip install websockets
```

## 2. WebSocket server 设计

`server.py` 是真实网络入口，使用轻量 `websockets` 库，不引入 FastAPI/Uvicorn。

### 2.1 WebSocketTransport

`WebSocketTransport` 把具体 WebSocket connection 适配为 `GatewayWebSocket`：

```python
transport = WebSocketTransport(connection)
await gateway.handle_device_ws(transport)
```

frame 规则：

1. JSON 必须使用 text frame。
2. audio 必须使用 binary frame。
3. 非法 JSON、非 object JSON、frame 类型不匹配时，下发最小 error JSON 并关闭连接。

### 2.2 run_server

```python
await run_server(gateway, host="0.0.0.0", port=8765)
```

规则：

1. `run_server()` 只监听连接并把 connection 交给 `Gateway`。
2. `main()` 先执行 `ensure_runtime_dependencies()`，再使用 `create_gateway_from_config_files()` 创建 Gateway。
3. server 不处理 `connect / hello / audio / cancel / end` 业务语义。
4. server 不直接调用 ASR / Agent / TTS provider。
5. 当前不做 TLS、认证、限流、健康检查和 provider shutdown。

## 3. runtime 设计

`runtime.py` 是 app 启动边界的 preflight，不参与设备协议，不创建 provider client，不进入 pipeline 主链路。

### 3.1 prepare_runtime_dependencies

```python
runtime = prepare_runtime_dependencies()
try:
    gateway = create_gateway_from_config_files()
    asyncio.run(run_server(gateway))
finally:
    runtime.close()
```

流程：

1. 读取现有 Agent/TTS client 配置。
2. 如果 Agent 指向本地 Hermes/OpenAI-compatible endpoint，检查 `host:port`，当前默认是 `127.0.0.1:8645`。
3. 如果 Agent config 包含 `hermes.profile`，把该值作为 `HERMES_PROFILE` 传给 Hermes CLI 脚本，例如 `deepseek-v4-flash`。
4. 如果 TTS provider 是 `gpt_sovits_api`，检查配置 URL，当前默认是 `127.0.0.1:9880`。
5. 端口已监听时直接返回，不记录为本次 app 自动启动的服务。
6. 端口未监听且 `PIXEL_SOUL_APP_AUTO_START_DEPS=1` 时，调用对应启动脚本，并在短时间内重试端口检查。
7. 端口仍不可用时抛 `RuntimeDependencyError`，server 不启动。
8. `RuntimeDependencyManager.close()` 只按反向顺序停止本次自动拉起的服务。

约束：

1. 默认不自动启动外部服务，避免 app 隐式改变本机运行状态。
2. 只检查本地地址：`127.0.0.1 / localhost / ::1 / 0.0.0.0`。
3. 远程 provider endpoint 不由 app runtime 做端口探测。
4. clients 仍只负责 provider 请求，不负责启动/停止服务。
5. 如果 gateway 创建失败或 server 运行异常，`main()` 仍必须进入 `runtime.close()`，避免自动拉起的服务残留。

### 3.2 scripts

本地开发可直接使用脚本：

```bash
bash cloud_new/scripts/check_cloud_new_runtime.sh
PIXEL_SOUL_APP_AUTO_START_DEPS=1 bash cloud_new/scripts/check_cloud_new_runtime.sh
HERMES_PROFILE=deepseek-v4-flash bash cloud_new/scripts/start_hermes_gateway.sh
HERMES_PROFILE=deepseek-v4-flash bash cloud_new/scripts/stop_hermes_gateway.sh
bash cloud_new/scripts/start_gpt_sovits_api.sh
bash cloud_new/scripts/stop_gpt_sovits_api.sh
```

## 4. Gateway 设计

Gateway 是框架无关的核心入口，不绑定 `websockets / FastAPI / aiohttp`。

### 3.1 运行期对象

```python
sessions: dict[str, DeviceSession]
```

`sessions` 只记录当前进程内活跃连接，不做持久化。

### 3.2 GatewayWebSocket

`GatewayWebSocket` 只要求最小 JSON/binary 收发能力，真实 WebSocket 框架后续在外层适配：

```python
class GatewayWebSocket(Protocol):
    async def recv_json(self, timeout_s: float | None = None) -> object: ...
    async def recv_binary(self) -> bytes: ...
    async def send_json(self, payload: dict[str, object]) -> None: ...
    async def send_binary(self, payload: bytes) -> None: ...
    async def close(self) -> None: ...
```

### 3.3 Gateway 主流程

伪代码：

```python
async def handle_device_ws(ws):
    session = None
    try:
        connect = await read_connect(ws)
        if connect is None:
            return

        session = device_session_factory(
            device_id=connect.device_id,
            transport=ws,
            audio_config=connect.audio_config,
            idle_timeout_s=idle_timeout_s,
        )

        old = sessions.get(connect.device_id)
        if old is not None:
            await old.close(reason="session_replaced")
        sessions[connect.device_id] = session

        await session.run(connect.payload)
    finally:
        if session is None:
            await ws.close()
            return
        if sessions.get(session.device_id) is session:
            sessions.pop(session.device_id, None)
```

Gateway 读取第一条 `connect` 后，不再读取该连接上的普通业务消息。`DeviceSession` 由注入的 factory 创建，Gateway 不创建 provider client，也不管理 `VoicePipeline` 生命周期。

实现顺序必须保持：

1. 先校验 `connect`。
2. 先创建新 `DeviceSession`。
3. 新 session 创建成功后，再关闭旧 session 并替换 `sessions[device_id]`。
4. 新 session 创建失败时，旧 session 继续保留。
5. `finally` 清理时必须使用 identity guard，避免旧 session 延迟结束误删新 session。

### 3.4 Gateway 校验

`device_id` 固定使用 `device_aabbccddeeff` 格式：`device_` 前缀 + 12 位小写十六进制 MAC。

音频配置只允许当前主链路支持的合理值：

- `input_audio_config.format`: `pcm_s16le / wav`
- `output_audio_config.format`: `pcm_s16le`
- input/output `sample_rate`: `16000 / 24000 / 48000`
- input/output `channels`: `1`
- input/output `bits_per_sample`: `16`

### 3.5 Gateway 错误

Gateway 只处理入口错误：

1. 第一帧不是 JSON。
2. 第一条消息不是 `connect`。
3. `device_id` 缺失或非法。
4. `input_audio_config / output_audio_config` 缺失或不支持。
5. 创建 `DeviceSession` 失败。

其他业务错误由 `DeviceSession` 返回给设备。

Gateway error JSON 使用最小结构：

```json
{
  "type": "error",
  "code": "invalid_connect",
  "message": "first message must be connect"
}
```

## 5. DeviceSession 设计

`DeviceSession` 的设计目标是让业务路径线性、直观，async 只保留在 WebSocket I/O 和现有 provider 边界。

### 4.1 DeviceWebSocketTransport

`DeviceSession` 不依赖具体 WebSocket 库。Transport 暴露最小 async I/O：

```python
class DeviceWebSocketTransport(Protocol):
    async def recv_json(self, timeout_s: float | None = None) -> dict[str, object]: ...
    async def recv_binary(self) -> bytes: ...
    async def send_json(self, payload: dict[str, object]) -> None: ...
    async def send_binary(self, payload: bytes) -> None: ...
    async def close(self) -> None: ...
```

### 4.2 Public API

```python
session = DeviceSession(
    device_id=device_id,
    pipeline=pipeline,
    transport=transport,
    audio_config=DeviceAudioConfig(...),
)

await session.run(connect_payload)
snapshot = session.snapshot()
```

约束：

1. 不对外暴露 async iterator。
2. 不返回 `SessionOutput`。
3. 不提供 `post_json()` 给 Gateway 做逐消息路由。
4. `run()` 内部循环接收并处理该设备消息。
5. 结果通过 transport 立即发送。

### 4.3 DeviceAudioConfig

`DeviceAudioConfig` 是连接创建时绑定的音频能力配置。DeviceSession 后续收到的 audio metadata 必须与它匹配。

```python
@dataclass(frozen=True)
class DeviceAudioStreamConfig:
    format: str = "pcm_s16le"
    sample_rate: int = 16000
    channels: int = 1
    bits_per_sample: int = 16

@dataclass(frozen=True)
class DeviceAudioConfig:
    input: DeviceAudioStreamConfig = field(default_factory=DeviceAudioStreamConfig)
    output: DeviceAudioStreamConfig = field(default_factory=DeviceAudioStreamConfig)
```

MVP 不提供运行期 `set_audio_config()`。

### 4.4 任务模型

DeviceSession 使用两个协程任务，业务形态接近“接收线程 + 语音工作线程”，实现上仍是 `asyncio.Task`：

```text
DeviceSession.run()
  -> start voice_worker once
  -> recv_loop reads websocket messages
  -> audio/hello wake job goes to voice_worker
  -> cancel cancels current voice job and keeps active session
  -> end/disconnect cancels worker job and closes transport
```

约束：

1. `voice_worker` 随 DeviceSession 创建，只创建一次。
2. `recv_loop` 不执行 ASR/Agent/TTS，不等待语音 turn 完成。
3. `voice_worker` 串行执行 wake/audio job。
4. worker 正忙或已有 pending job 时，新 `audio` 返回 `voice_pipeline_busy`，不排队。
5. worker 正忙或已有 pending job 时，`recv_loop` 暂停 idle timeout，避免长语音任务被误判为空闲。
6. `cancel` 触发 `set_cancel_requested(True)`，取消当前 worker task 后重启常驻 worker，并保留 active session。
7. `end / disconnect / idle timeout` 触发 `set_cancel_requested(True)`，取消 worker task 并关闭连接；取消路径由 DeviceSession 收口，不向设备暴露内部 `CancelledError`。

### 4.5 主循环

`connect` 已由 Gateway 读取和校验，DeviceSession 只负责确认本次连接并发送 `connect_ack`：

```python
async def run(connect_payload):
    await handle_connect(connect_payload)
    start_voice_worker()

    try:
        while True:
            timeout_s = None if voice_worker_busy() else idle_timeout_s
            try:
                msg = await transport.recv_json(timeout_s=timeout_s)
            except asyncio.TimeoutError:
                await close(reason="idle_timeout")
                return

            if msg["type"] == "hello":
                await handle_hello(msg)
                continue

            if msg["type"] == "audio":
                if not valid_audio_metadata(msg):
                    await send_error(...)
                    await drain_rejected_audio_binary()
                    continue
                audio = await recv_binary_with_timeout(idle_timeout_s)
                if audio is None:
                    await send_error("audio_binary_missing", ...)
                    continue
                submit_audio_job(msg, audio)
                continue

            if msg["type"] == "cancel":
                await handle_cancel(msg)
                continue

            if msg["type"] == "end":
                if not valid_end_session_id(msg):
                    await send_error(...)
                    continue
                await handle_end(msg)
                return

            await send_error("unsupported_message_type", ...)
        finally:
            await best_effort_end()
            await best_effort_close_transport()
```

`handle_connect()` 只做本次连接确认：

1. 校验 `connect_payload.device_id == self.device_id`。
2. 发送 `connect_ack`，回显已绑定的 `input_audio_config / output_audio_config`。
3. 不创建 `active_session_id / agent_session_key / turn_id`。
4. 不触发冷启动问候。

`handle_hello()` 采用设备侧 `session_id`：

1. `hello.session_id` 必填，必须是非空字符串。
2. 首次 hello 设置 `active_session_id = hello.session_id`。
3. `agent_session_key` 仍由 Cloud 内部根据 `device_id + session_id` 派生。
4. 重复 hello 的 `session_id` 必须与 active session 相同，否则返回 `session_id_mismatch`。

### 4.6 turn 处理

```text
audio metadata + binary
  -> validate session_id/turn_id
  -> wait binary with idle_timeout_s
  -> validate audio metadata
  -> current_turn_id = metadata.turn_id
  -> enqueue voice job

voice_worker
  -> VoicePipeline.transcribe_audio()
  -> route_pre_agent_text()
  -> control-only: send device_control
  -> normal: VoicePipeline.run_text_turn(send_chunk=...)
  -> clear current_turn_id
```

`send_chunk` 由 DeviceSession 提供，只负责把 `PipelineAudioChunk` 转成设备协议 JSON + PCM binary：

```python
await pipeline.run_text_turn(..., send_chunk=send_chunk)
```

约束：

1. DeviceSession 不再 `async for` 消费 VoicePipeline。
2. VoicePipeline 生成 chunk 后立即调用 `send_chunk(chunk)`。
3. `send_chunk` 不下沉 WebSocket 或 JSON 协议到 VoicePipeline；协议仍由 DeviceSession 封装。
4. DeviceSession 执行 `end/close` 时设置 `set_cancel_requested(True)`、取消 `voice_worker` task 并清状态，VoicePipeline 在可取消边界尽快停止。
5. audio turn 执行期间 `recv_loop` 仍继续读取同设备消息，因此 `end` 可以及时取消当前 voice job。
6. audio metadata 在读取 binary 前被拒绝时，DeviceSession best-effort drain 紧随的一帧 binary，避免下一轮 `recv_json()` 读到残留音频帧。

### 4.7 错误边界

DeviceSession 负责：

- `session_not_started`
- `voice_pipeline_busy`
- `invalid_hello`
- `invalid_end`
- `invalid_audio_metadata`
- `invalid_cancel / session_id_mismatch / turn_id_mismatch`
- `device_control`
- `turn_cancelled`
- `PipelineError` 到 error JSON
- idle timeout `disconnect`

DeviceSession 不负责：

- 第一条 connect JSON 解析。
- connect audio config 支持性校验。
- provider 原始错误细节透传。

设备侧 error `message` 只使用稳定短消息。`internal_error`、provider 原始异常、模型栈信息、URL、token 等详细信息只进入 Cloud 日志。

### 4.8 cancel、打断与关闭

当前 MVP 的打断是 best-effort，不强杀本地模型推理。`cancel` 只取消当前 turn 或播放等待，不结束 active session；`end / disconnect / idle timeout` 会结束 active session 并关闭连接。

触发来源：

1. 设备发送 `cancel`。
2. 设备发送 `end`。
3. WebSocket 断开。
4. 等待下一条消息超时。

`cancel` 实现：

```text
cancel
  -> validate session_id and optional turn_id
  -> set_cancel_requested(True) if voice job running
  -> discard pending voice jobs
  -> cancel and restart voice_worker
  -> send turn_cancelled
  -> keep active_session_id / agent_session_key
```

当前 worker 实现：

```text
end / disconnect / idle timeout
  -> set_cancel_requested(True) if turn running
  -> cancel voice_worker task
  -> clear active_session_id / agent_session_key / current_turn_id
  -> best-effort send session_ended if websocket still usable
  -> best-effort send disconnect(reason=...) if cloud actively closes
  -> best-effort close transport
```

约束：

1. turn 取消后，`send_chunk` 必须丢弃该 turn 的迟到 chunk。
2. 取消路径由 DeviceSession 收口，不向设备暴露内部 `CancelledError`；对设备侧只体现为 session cleanup 或最小 error/event 下行。
3. ASR/TTS 排队 job 如果 provider 支持取消，应跳过或取消。
4. ASR/TTS 已进入本地模型推理时不强杀。
5. Gateway 不参与 cancel，不缓存下行，也不重新路由业务消息。
6. 设备上行 `end.session_id` 必须匹配当前 active session；否则不执行 cleanup。
7. cleanup 发送失败不影响内部状态和 worker 清理完成。

### 4.9 后续协议降噪优化

当前 MVP 下行音频保持 `audio_chunk JSON + PCM binary`：每个 PCM binary 前都有一条自描述 JSON，便于设备侧无状态校验 `session_id / turn_id / kind / audio_format / bytes_len`。

如果后续 TTS 输出被切成大量小 chunk，JSON 频次成为设备侧解析和内存压力，可升级为显式音频流状态协议：

```text
audio_stream_start
  -> binary PCM frame * N
  -> audio_stream_end
```

设计约束：

1. `DeviceSession` 在每次开始下发 wake/reply 音频前发送 `audio_stream_start`，携带 `session_id / turn_id / stream_id / kind / text / audio_format / sample_rate / channels / bits_per_sample`。
2. `audio_stream_start` 后的连续 PCM binary frame 默认归属该 `stream_id`，不再要求每个 binary 前附带 `audio_chunk` JSON。
3. `audio_stream_end` 携带 `session_id / turn_id / stream_id / total_bytes / duration_ms`。
4. 设备侧必须维护 active audio stream；收到无 active stream 的 binary、stream_id 不匹配、session/turn 已失效时，必须丢弃并报协议错误或结束播放。
5. `cancel / end / disconnect / new turn` 必须立即使当前 audio stream 失效，防止旧回复继续播放。
6. 该优化属于下一步协议降噪和流式播放优化，不作为当前 MVP 阻塞项。

## 6. factory 设计

### 6.1 create_device_session_factory

```python
def create_device_session_factory(
    *,
    asr_client: AsrClient,
    agent_client: AgentClient,
    tts_client: TtsClient,
    pipeline_config: VoicePipelineConfig | None = None,
) -> DeviceSessionFactory:
    ...
```

返回给 Gateway 使用的 session factory。每次设备连接创建 `DeviceSession` 时：

1. 复用传入的 ASR / Agent / TTS provider clients。
2. 新建一个独立 `VoicePipeline`。
3. 用当前 `device_id / transport / audio_config / idle_timeout_s` 创建 `DeviceSession`。
4. 根据 `audio_config.output` 派生该 session 的 `VoicePipelineConfig.target_*`，确保下行 chunk 采样率和设备声明一致。

### 6.2 create_gateway

```python
def create_gateway(
    *,
    asr_client: AsrClient,
    agent_client: AgentClient,
    tts_client: TtsClient,
    pipeline_config: VoicePipelineConfig | None = None,
    idle_timeout_s: float | None = None,
) -> Gateway:
    ...
```

使用现有 provider clients 组装 `Gateway`。

### 6.3 create_gateway_from_config_files

```python
def create_gateway_from_config_files(
    *,
    asr_config_path: str | Path | None = None,
    agent_config_path: str | Path | None = None,
    tts_config_path: str | Path | None = None,
    pipeline_config: VoicePipelineConfig | None = None,
    idle_timeout_s: float | None = None,
) -> Gateway:
    ...
```

从现有 client 配置文件创建 provider clients，再调用 `create_gateway()`。该函数不启动 server，不新增配置系统。

### 6.4 factory 约束

1. provider client 可在多个设备 session 间复用。
2. 每个 `DeviceSession` 创建独立 `VoicePipeline`，避免 cancel 状态串扰。
3. app factory 不启动真实 WebSocket server。
4. app factory 不处理 WebSocket 协议。
5. app factory 不读取额外配置系统。

默认组装方式：

```python
gateway = create_gateway(asr_client=asr, agent_client=agent, tts_client=tts)
gateway = create_gateway_from_config_files(...)
```

## 7. app 层导出

`__init__.py` 暴露 app 层主入口：

```python
from cloud_new.app.device_session import DeviceAudioConfig, DeviceAudioStreamConfig, DeviceSession, DeviceWebSocketTransport
from cloud_new.app.factory import create_device_session_factory, create_gateway, create_gateway_from_config_files
from cloud_new.app.gateway import Gateway, GatewayWebSocket
from cloud_new.app.server import WebSocketTransport, main, run_server
```

外层 server 适配代码应优先依赖这些导出，而不是跨层直接创建 provider 或 pipeline。

## 8. 测试计划

默认 app 单测使用 fake transport、fake session factory 和 fake pipeline。

Gateway 默认单测覆盖：

1. 第一条必须是 `connect`。
2. 合法 `connect` 创建 `DeviceSession`。
3. Gateway 调用 `session.run(connect)`。
4. `run()` 返回后移除 `sessions[device_id]`。
5. 同一 `device_id` 新连接会关闭旧 session。
6. 新 session 创建失败时旧 session 继续保留。
7. 旧 session 延迟结束时不误删新 session。
8. Gateway 不消费 `hello / audio / cancel / end`。
9. `device_id`、`input_audio_config` 和 `output_audio_config` 非法值会被拒绝。

DeviceSession 默认单测覆盖：

1. `run(connect)` 发送 `connect_ack`。
2. `hello.session_id` 创建 active session，重复相同 `session_id` 的 hello 幂等。
3. 缺失 `hello.session_id` 返回 `invalid_hello`。
4. `audio.turn_id` 产出 `audio_chunk` JSON 和 binary。
5. control-only 不调用 TTS。
6. 未 hello 的 audio 返回 `session_not_started`。
7. 缺失 `audio.turn_id` 返回 `invalid_audio_metadata`。
8. metadata 非法返回 `invalid_audio_metadata`。
9. audio metadata 必须匹配 `DeviceAudioConfig.input`。
10. provider error 转成 error JSON。
11. `end.session_id` 必填且必须匹配；合法 `end` 和 disconnect 做 cleanup。
12. idle timeout 做 cleanup。
13. `connect` 不创建 active session，也不触发 wake turn。
14. turn cancel 后不继续下发该 turn 的 audio chunk。
15. voice worker 正忙时，新 audio 返回 `voice_pipeline_busy`。
16. `recv_loop` 在 voice job 执行期间仍能处理 `cancel / end`。
17. `cancel` 取消当前 voice job 后保留 active session。
18. idle timeout 下发 `disconnect(reason="idle_timeout")`。
19. 非法 audio metadata 后跟 binary 时会 drain binary，不污染下一轮 audio。
20. `internal_error` 和 provider error 不向设备透传原始异常文本。

app 本地集成测试覆盖：

1. `Gateway -> DeviceSession -> VoicePipeline -> fake ASR/Agent/TTS` 主链路。
2. `connect -> hello(session_id) -> audio(turn_id) + binary -> audio_chunk JSON + PCM binary`。
3. ASR 文本进入 Agent，Agent delta 切句后进入 TTS。
4. control-only 文本短路为 `device_control`，不调用 Agent/TTS。
5. voice worker 忙时第二条 audio 返回 `voice_pipeline_busy`。
6. output config 为 24k 时，下行 `audio_chunk.sample_rate` 为 24000。
7. 下行 `event / audio_chunk / error` 回显设备侧 `session_id / turn_id`。
8. `end` 关闭 session，且下行不泄漏 `agent_session_key`。

server 默认单测覆盖：

1. `WebSocketTransport.recv_json()` 解析 text JSON。
2. JSON 收到 binary frame 时返回协议错误并关闭。
3. 非法 JSON / 非 object JSON 返回协议错误并关闭。
4. `recv_binary()` 接收 binary frame，拒绝 text frame。
5. `send_json()` 发送 text frame。
6. `send_binary()` 发送 bytes frame。

server 场景记录：

```bash
PIXEL_SOUL_APP_SCENARIO_RECORD=1 python3 -m unittest cloud_new.tests.app.test_server.WebSocketServerE2ETests.test_real_websocket_e2e_writes_scenario_record
```

输出目录：

```text
cloud_new/tests/record/v0.6/scenarios/app_websocket_server_e2e/latest/
```

真实打断 / 断连场景记录：

```bash
PIXEL_SOUL_SESSION_REAL_SMOKE=1 PIXEL_SOUL_ASR_SMOKE_WAV=/path/to/input.wav python3 -m unittest \
  cloud_new.tests.app.test_device_session_real_smoke.DeviceSessionRealSmokeTests.test_real_interrupt_during_audio_turn_records_cleanup \
  cloud_new.tests.app.test_device_session_real_smoke.DeviceSessionRealSmokeTests.test_real_disconnect_during_audio_turn_records_cleanup
```

输出目录：

```text
cloud_new/tests/record/v0.6/scenarios/app_device_session_real_interrupt_during_turn/latest/
cloud_new/tests/record/v0.6/scenarios/app_device_session_real_disconnect_during_turn/latest/
```

真实 provider smoke 不属于 app 默认单测，必须显式环境变量开启。
