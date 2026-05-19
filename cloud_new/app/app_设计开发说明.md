# cloud_new/app 设计开发说明

## 1. 文件边界

```text
cloud_new/app/
  server.py
  gateway.py
  device_session.py
  factory.py
  __init__.py
```

| 文件 | 职责 |
| --- | --- |
| `server.py` | 真实 WebSocket server 和 text/binary frame 适配。 |
| `gateway.py` | 第一帧 `connect` 校验、设备连接映射和 session factory 调用。 |
| `device_session.py` | 单设备连接 owner，处理 hello/audio/cancel/end 和下行协议。 |
| `factory.py` | 组装 provider clients、VoicePipeline、DeviceSession、Gateway。 |
| `__init__.py` | 暴露 app 层公开入口。 |

## 2. server 设计

`WebSocketTransport` 暴露最小 I/O：

```python
async def recv_json(timeout_s: float | None = None) -> dict[str, object]: ...
async def recv_binary() -> bytes: ...
async def send_json(payload: dict[str, object]) -> None: ...
async def send_binary(payload: bytes) -> None: ...
async def close() -> None: ...
```

`run_server()` 只监听连接并交给 Gateway：

```python
async with websockets.serve(handle_connection, host, port, ping_interval=None):
    await asyncio.Future()
```

默认：

```text
CLOUD_NEW_IDLE_TIMEOUT_S = 60.0
```

server 不启动 provider，不做业务路由。

## 3. Gateway 设计

Gateway 只处理连接入口：

```text
recv connect
  -> validate
  -> create DeviceSession
  -> replace old session after new session is ready
  -> await session.run(connect_payload)
  -> identity guard cleanup
```

Gateway 不消费 `hello/audio/cancel/end`。

## 4. DeviceSession 任务模型

`DeviceSession` 使用一个 recv loop 和一个常驻 voice worker：

```text
run()
  -> send connect_ack
  -> start voice_worker
  -> recv_loop

recv_loop
  -> recv_json(timeout_s=_recv_timeout_s())
  -> hello/audio/cancel/end dispatch

voice_worker
  -> queue wake/audio job
  -> call VoicePipeline
  -> send audio_chunk JSON + binary
```

关键约束：

- recv loop 不执行 ASR/Agent/TTS。
- voice worker 串行执行 wake/audio job。
- voice worker busy 时，新 audio 直接返回 `voice_pipeline_busy`。
- voice worker busy 时暂停 idle timeout，但 recv loop 仍用短 tick 读取设备消息。

## 5. timeout 设计

cloud_new 当前只保留连接级 idle timeout：

```text
idle_timeout_s = 60
```

规则：

```text
voice worker idle:
  recv_json(timeout_s=60)

voice worker busy:
  recv_json(timeout_s=min(60, 0.5))
  超时后 continue，不关闭连接
```

如果非 busy 状态 60 秒没有设备上行 JSON：

```text
close(reason="idle_timeout")
  -> best-effort session_ended
  -> best-effort disconnect(reason="idle_timeout")
  -> close transport
```

不再保留 `turn_progress_timeout`：

- `DeviceSession` 不再创建 turn progress watchdog。
- `VoicePipeline` 不再接收 `progress_cb`。
- turn 内部卡死由设备侧 `AIService` 45 秒 recv watchdog 收口，设备会上行 `end(reason="device_recv_watchdog_timeout")`。

## 6. audio turn 设计

```text
audio metadata
  -> validate active session / turn_id / audio config
  -> recv binary
  -> current_turn_id = turn_id
  -> enqueue _VoiceJob(kind="audio")

voice_worker
  -> VoicePipeline.transcribe_audio(audio)
  -> route_pre_agent_text(transcript)
  -> control route:
       send device_control
       stop/end session or turn_done
  -> normal route:
       VoicePipeline.run_text_turn(..., send_chunk=send_chunk)
  -> send turn_done
```

`send_chunk` 只在 DeviceSession 中封装设备协议：

```text
PipelineAudioChunk
  -> audio_chunk JSON
  -> binary PCM
```

## 7. cancel / end 设计

`cancel`：

```text
validate session_id / optional turn_id
  -> cancel current voice worker job if busy
  -> restart voice worker
  -> send turn_cancelled
  -> keep active session
```

`end`：

```text
validate session_id
  -> log optional reason
  -> _end_active_session(cancel_worker=True)
  -> send session_ended
  -> run() returns
  -> close transport
```

设备侧 watchdog timeout 使用：

```json
{"type":"end","session_id":"sess_xxx","reason":"device_recv_watchdog_timeout"}
```

cloud_new 收到后不再额外下发 `disconnect`，因为这是设备主动关闭。

## 8. VoicePipeline 边界

DeviceSession 调用：

```python
transcript = await pipeline.transcribe_audio(audio)
await pipeline.run_text_turn(..., send_chunk=send_chunk)
await pipeline.run_wake_turn(..., send_chunk=send_chunk)
```

`VoicePipeline` 不知道 WebSocket、不知道设备 JSON、不知道 timeout。

## 9. 测试要求

app 单测覆盖：

- `connect_ack`。
- `hello` 建 session 和 wake greeting。
- `audio` 生成 audio_chunk + binary。
- 控制词不进入 Agent/TTS。
- `end(reason="device_recv_watchdog_timeout")` 清理 session。
- idle timeout 下发 `disconnect(reason="idle_timeout")`。
- worker busy 时 idle timeout 暂停。
- worker busy 时第二条 audio 返回 `voice_pipeline_busy`。
- provider error 转稳定 error JSON。

server 单测覆盖：

- text JSON / binary frame 类型校验。
- 默认 idle timeout 为 60 秒。
- 环境变量覆盖 idle timeout。
