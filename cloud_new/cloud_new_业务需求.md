# cloud_new 业务需求

本文定义 `cloud_new` 的业务目标、典型场景和边界。`cloud_new` 是 Pixel Soul Manga 的云端交互后端，服务设备侧 AI 对话主链路。

```text
ESP32 Device
  -> WebSocket
  -> app Gateway / DeviceSession
  -> pipeline VoicePipeline
  -> ASR / Agent / TTS clients
```

## 1. 业务目标

`cloud_new` 需要完成一条最小但完整的语音交互链路：

1. 接收设备连接和拆分的上下行音频配置。
2. 处理设备唤醒、首轮问候和普通语音轮次。
3. 将用户音频转成文本，再生成回复，再转成设备可播报音频。
4. 返回最小协议事件、控制结果、错误信息和 PCM 音频块。
5. 支持真实 provider smoke，验证 ASR / Agent / TTS / 归一化链路可用。
6. 采用设备侧生成的 `session_id / turn_id` 作为协议 ID，并在下行回显。

## 2. 典型业务场景

### 2.1 设备连接

设备先发 `connect`，Cloud 校验 `device_id`、`input_audio_config` 和 `output_audio_config`，然后建立本次连接的 `DeviceSession`。

场景结果：

- 连接成功时返回 `connect_ack`。
- `connect_ack` 回显本次生效的上下行音频配置。
- 不创建长期设备注册。
- 不启动 AI session。

### 2.2 唤醒和首轮问候

设备进入 AI Footer 或收到唤醒词后，Cloud 进入一个 active session，并可返回一段简短的冷启动问候。

场景结果：

- 首次 `hello` 可触发 `wake_greeting`。
- 重复 `hello` 保持幂等。
- `session_id` 由设备生成，Cloud 采用并回显。
- `agent_session_key` 只在 Cloud 内部使用。

### 2.3 语音对话

设备上传一轮音频后，Cloud 依次完成：

```text
audio -> ASR -> pre_agent_router -> Agent stream -> TTS -> PCM chunk
```

场景结果：

- 普通文本进入 Agent。
- Agent 流式回复按句切分后立即合成。
- Cloud 返回 JSON 元数据 + PCM binary。
- `turn_id` 由设备生成，Cloud 采用并回显。
- metadata 被拒绝但设备已紧随发送 binary 时，Cloud 丢弃该 binary，避免下一轮协议流错位。

### 2.4 控制词短路

像“停下”“取消”这类指令不走完整 Agent/TTS 链路，直接返回控制结果。

场景结果：

- 不调用 Agent / TTS。
- 返回最小 `device_control` 结果。

### 2.5 背压与错误

当 ASR / Agent / TTS 忙、音频元数据非法、音频缺失或空回复时，Cloud 返回最小错误。

场景结果：

- `voice_pipeline_busy`
- `asr_provider_busy`
- `tts_provider_busy`
- `invalid_audio_metadata`
- `audio_binary_missing`
- `audio_empty_transcript`
- `agent_empty_reply`
- 设备可见错误只包含稳定短消息，不透传 provider 原始异常细节。

### 2.6 cancel 打断

设备需要抢话、停止 AI 等待或停止当前播放时，发送 `cancel`，Cloud 取消当前 turn/播放等待，但保留 active session。

场景结果：

- 返回 `turn_cancelled`。
- 当前有 running turn 时停止后续下行并清理 `current_turn_id`。
- 当前没有 running turn 时返回 no-op 成功事件。
- active session 保留，设备可继续上传下一轮 audio。

### 2.7 结束与断连

设备发送合法 `end(session_id)`、WebSocket 断开或 idle timeout 触发时，Cloud 清理当前 session。

场景结果：

- 关闭当前 active session。
- `end.session_id` 必须匹配当前 active session，否则不关闭。
- 丢弃迟到 chunk。
- idle timeout 或连接替换时下发 `disconnect(reason=...)`。
- 断线 cleanup 的下行发送是 best-effort，发送失败不影响内部清理完成。
- 不泄漏内部 session key。

### 2.8 同一设备连接替换

当同一 `device_id` 发起新连接时，Cloud 允许新连接接管当前设备映射。

场景结果：

- 先创建新 `DeviceSession`。
- 新连接创建成功后再关闭旧连接。
- 旧连接延迟结束时，不误删新连接。
- 旧连接收到 `disconnect(reason="session_replaced")`。
- Cloud 只保留当前进程内最新有效连接。

#### 2.8.1 空闲后断开链接

当设备长时间没有新消息、且当前没有忙碌的语音任务时，Cloud 可以按 idle timeout 主动关闭连接。

场景结果：

- 关闭当前 WebSocket。
- 清理当前 active session。
- 下发 `disconnect(reason="idle_timeout")`。
- 不继续保留该连接的上下文。

#### 2.8.2 设备主动断开连接

当设备主动发送带当前 `session_id` 的 `end` 时，Cloud 立刻结束当前 session。

场景结果：

- 尽快取消当前 turn。
- 发送或记录 `session_ended`。
- 清理 `active_session_id / agent_session_key / current_turn_id`。

### 2.9 本地启动/关闭

本地开发和真实 smoke 前，开发者通过脚本显式启动/关闭 cloud_new 依赖服务。

场景结果：

- `start_cloud_new.sh` 串行启动 Hermes gateway、GPT-SoVITS API，再启动 cloud_new WebSocket server。
- cloud_new server 在当前终端前台等待，便于查看日志和用 `Ctrl+C` 停止。
- `stop_cloud_new.sh` 按 cloud_new server、GPT-SoVITS、Hermes 的顺序停止服务。
- 每个脚本使用 PID 文件和端口检查确认启动/关闭结果。
- app 层不自动启动或停止 Hermes / GPT-SoVITS。

### 2.10 真实 smoke

在开发和发版前，`cloud_new` 需要用真实 provider 做少量 smoke，确认：

- 真实 ASR 能识别音频。
- 真实 Agent 能返回文本流。
- 真实 TTS 能生成可播放 PCM。
- 真实 app 主链路能跑通一次。
- 连接空闲关闭和主动断开能正确清理 session。
- 同一 `device_id` 新连接能够替换旧连接。

## 3. 业务边界

`cloud_new` 不负责：

1. 设备认证和账号体系。
2. CSV / 数据库设备记忆。
3. Web 管理后台。
4. 复杂 session registry。
5. 长期聊天记忆。
6. 大型消息队列或跨设备调度。
7. 强实时打断底层模型推理。

## 4. 相关文档

| 文档 | 作用 |
|---|---|
| [cloud_new_设计开发说明.md](./cloud_new_设计开发说明.md) | 顶层分层与接口契约 |
| [app/app_业务需求.md](./app/app_业务需求.md) | app 层业务需求 |
| [app/app_设计开发说明.md](./app/app_设计开发说明.md) | app 层设计开发说明 |
| [pipeline/voice_pipeline_业务需求.md](./pipeline/voice_pipeline_业务需求.md) | VoicePipeline 业务需求 |
| [pipeline/voice_pipeline_设计开发说明.md](./pipeline/voice_pipeline_设计开发说明.md) | VoicePipeline 设计开发说明 |
| [clients/CLIENT_OVERVIEW.md](./clients/CLIENT_OVERVIEW.md) | clients 总览 |
| [测试策略.md](./测试策略.md) | 测试分层与 smoke 规则 |
