# VoicePipeline 设计开发说明

本文描述 `cloud_new/pipeline` 的最小实现。该目录只承载语音 pipeline 和直接相关 helper，不承载设备连接会话。

## 1. 模块定位

`cloud_new/pipeline` 不承载设备会话。设备协议、`device_id` 连接生命周期和下行 JSON/binary 发送由 `cloud_new/app/device_session.py` 负责。

当前目录只保留：

1. `types.py`：pipeline 输入音频、session/turn id 工具。
2. `pre_agent_router.py`：ASR 文本后的控制词路由。
3. `voice_pipeline.py`：ASR -> Agent stream -> TTS -> PCM chunk。
4. `events.py`：历史轻量事件类型，后续如无真实调用方可继续删除。

## 2. VoicePipeline

`VoicePipeline` 只做语音主链路，不知道 WebSocket、JSON、设备连接或 Gateway 状态。

```python
class VoicePipeline:
    async def transcribe_audio(self, audio: AudioTurnInput) -> str: ...
    async def run_text_turn(..., send_chunk: ChunkSender) -> None: ...
    async def run_wake_turn(..., send_chunk: ChunkSender) -> None: ...
```

核心顺序：

```text
AudioTurnInput -> ASR -> transcript
Agent stream delta -> 内联按字缓存切句
句子 ready -> TTS -> normalize -> PipelineAudioChunk
send_chunk(PipelineAudioChunk)
```

约束：

1. 不调用 `pre_agent_router`。
2. 不生成设备协议 JSON。
3. 不生成 `session_started / session_ended` 等 app 事件。
4. 不暴露 `agent_session_key` 到任何输出。
5. `tts_provider_busy` 直接抛 `PipelineError("tts_provider_busy")`，由 app 层结束本 turn。
6. 不向 app 层暴露 async iterator；chunk 一生成就调用 app 层传入的 `send_chunk`。

## 3. pre_agent_router

`pre_agent_router` 是 ASR 后、Agent 前的轻量路由：

1. 空文本不进入 Agent。
2. 停止类、设备动作类文本 exact-match 后短路。
3. 包含控制词但不是完全匹配的普通句子继续进入 Agent。
4. 反馈类文本进入 Agent，并附带 `agent_hint`。

该 helper 当前由 `app.DeviceSession` 调用。

## 4. 类型边界

`AudioTurnInput` 和 `AudioUploadInfo` 是 pipeline 输入 SDU：

```python
AudioTurnInput(
    audio=b"...",
    upload=AudioUploadInfo(...),
    trace_id="optional",
)
```

不加入：

1. `user_id / profile_id / guest_user_id`
2. WebSocket frame 信息
3. 设备 UI 状态
4. Gateway 协议字段

`derive_agent_session_key()`、`new_session_id()`、`new_turn_id()` 当前仍放在 `types.py`，供 app 层创建 Cloud 内部 session/turn 身份。后续如果 app 身份逻辑变复杂，再迁移到 `cloud_new/app/ids.py`。

## 5. app 层关系

`app.DeviceSession` 负责：

1. `connect / hello / audio / end` JSON 语义。
2. `device_id / active_session_id / agent_session_key / current_turn_id`。
3. `pre_agent_router` 调用。
4. `VoicePipeline` 调用。
5. 通过 `DeviceTransport` 发送 JSON 和 binary。
6. 提供 `send_chunk(chunk)` 给 `VoicePipeline`，但不消费 pipeline 内部流。
7. 通过常驻 `voice_worker` 串行调用 `VoicePipeline`；pipeline 本身不创建设备级 worker。

因此 pipeline 层不再输出 `SessionOutput`，也不再保留 `DeviceSession` 类。

## 6. 测试边界

默认测试：

```bash
python3 -m unittest discover -s cloud_new/tests/pipeline
python3 -m unittest discover -s cloud_new/tests/app
```

测试原则：

1. `tests/pipeline` 只测 pipeline/helper。
2. `tests/app` 测设备协议会话包装。
3. 真实 provider smoke 必须显式环境变量开启。
4. mock 只用于稳定编排测试，不替代真实 provider 可用性结论。
