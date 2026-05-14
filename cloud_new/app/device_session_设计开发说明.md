# DeviceSession 设计开发说明

本文描述 `DeviceSession` 的最小实现。设计目标是让业务路径线性、直观，async 只保留在 WebSocket I/O 和现有 provider 边界。

## 1. Transport 接口

`DeviceSession` 不依赖具体 WebSocket 库。Transport 暴露最小 async I/O：

```python
class DeviceWebSocketTransport(Protocol):
    async def recv_json(self, timeout_s: float | None = None) -> dict[str, object]: ...
    async def recv_binary(self) -> bytes: ...
    async def send_json(self, payload: dict[str, object]) -> None: ...
    async def send_binary(self, payload: bytes) -> None: ...
    async def close(self) -> None: ...
```

## 2. Public API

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

## 3. 任务模型

DeviceSession 使用两个协程任务，业务形态接近“接收线程 + 语音工作线程”，实现上仍是 `asyncio.Task`：

```text
DeviceSession.run()
  -> start voice_worker once
  -> recv_loop reads websocket messages
  -> audio/hello wake job goes to voice_worker
  -> end/disconnect cancels worker job and closes transport
```

约束：

1. `voice_worker` 随 DeviceSession 创建，只创建一次。
2. `recv_loop` 不执行 ASR/Agent/TTS，不等待语音 turn 完成。
3. `voice_worker` 串行执行 wake/audio job。
4. worker 正忙或已有 pending job 时，新 `audio` 返回 `voice_pipeline_busy`，不排队。
5. `end / disconnect / idle timeout` 触发 `set_cancel_requested(True)`，并取消 worker task；取消路径由 DeviceSession 收口，不向设备暴露内部 `CancelledError`。

## 4. 主循环

`connect` 已由 Gateway 读取和校验，DeviceSession 只负责确认本次连接并发送 `connect_ack`：

```python
async def run(connect_payload):
    await handle_connect(connect_payload)
    start_voice_worker()

    try:
        while True:
            msg = await transport.recv_json(timeout_s=idle_timeout_s)

            if msg["type"] == "hello":
                await handle_hello(msg)
                continue

            if msg["type"] == "audio":
                audio = await transport.recv_binary()
                submit_audio_job(msg, audio)
                continue

            if msg["type"] == "end":
                await handle_end(msg)
                continue

            await send_error("unsupported_message_type", ...)
    finally:
        await best_effort_end()
        await transport.close()
```

`handle_connect()` 只做本次连接确认：

1. 校验 `connect_payload.device_id == self.device_id`。
2. 发送 `connect_ack`，回显已绑定的 `DeviceAudioConfig`。
3. 不创建 `active_session_id / agent_session_key / turn_id`。
4. 不触发冷启动问候。

audio turn 执行期间 `recv_loop` 仍继续读取同设备消息，因此 `end` 可以及时取消当前 voice job。

## 5. turn 处理

```text
audio metadata + binary
  -> validate metadata
  -> new turn_id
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

## 6. 错误边界

DeviceSession 负责：

- `session_not_started`
- `voice_pipeline_busy`
- `invalid_audio_metadata`
- `device_control`
- `PipelineError` 到 error JSON
- idle timeout cleanup

不负责：

- 第一条 connect JSON 解析。
- connect audio config 支持性校验。
- provider 原始错误细节透传。

## 7. 打断与关闭

当前 MVP 的打断是 best-effort，不强杀本地模型推理。

触发来源：

1. 设备发送 `end`。
2. WebSocket 断开。
3. 等待下一条消息超时。
4. 后续可选新增 `cancel`，只取消当前 turn，不结束 active session。

当前 worker 实现：

```text
end / disconnect / idle timeout
  -> set_cancel_requested(True) if turn running
  -> cancel voice_worker task
  -> clear active_session_id / agent_session_key / current_turn_id
  -> send session_ended if websocket still usable
  -> close transport
```

约束：

1. turn 取消后，`send_chunk` 必须丢弃该 turn 的迟到 chunk。
2. 取消路径由 DeviceSession 收口，不向设备暴露内部 `CancelledError`；对设备侧只体现为 session cleanup 或最小 error/event 下行。
3. ASR/TTS 排队 job 如果 provider 支持取消，应跳过或取消。
4. ASR/TTS 已进入本地模型推理时不强杀。
5. Gateway 不参与 cancel，不缓存下行，也不重新路由业务消息。

## 8. 测试计划

默认单测使用 fake transport 和 fake pipeline：

1. `run(connect)` 发送 `connect_ack`。
2. `hello` 创建 active session，重复 hello 幂等。
3. `audio` 产出 `audio_chunk` JSON 和 binary。
4. control-only 不调用 TTS。
5. 未 hello 的 audio 返回 `session_not_started`。
6. metadata 非法返回 `invalid_audio_metadata`。
7. provider error 转成 error JSON。
8. `end` 和 disconnect 做 cleanup。
9. idle timeout 做 cleanup。
10. `connect` 不创建 active session，也不触发 wake turn。
11. turn cancel 后不继续下发该 turn 的 audio chunk。
12. voice worker 正忙时，新 audio 返回 `voice_pipeline_busy`。
13. `recv_loop` 在 voice job 执行期间仍能处理 `end`。
14. audio metadata 必须匹配 `DeviceAudioConfig`。

真实 provider smoke 必须显式环境变量开启。
