# Pixel Soul Cloud 架构 v0.5-interaction

## 1. 云端定位

Pixel Soul Cloud 是自研云端 AI 服务，负责设备会话、ASR、LLM、TTS、角色设定、日志和设备管理。

ESP32 不直接对接第三方 AI API，不保存第三方 API Key。所有 AI 能力通过 Pixel Soul Cloud 提供。

## 2. 总体架构

```text
ESP32 Device
  CustomCloudAIClient
  AudioService
  ChatOverlayController
        ↓ WebSocket / HTTPS
Pixel Soul Cloud
  Gateway
  Session Manager
  Conversation Orchestrator
  ASR Adapter
  LLM Adapter
  TTS Adapter
  Device Registry
  Persona Config
  Logs / Metrics
```

## 3. 模块职责

### Gateway

- 管理 WebSocket 连接。
- 鉴权设备。
- 接收音频帧。
- 下发状态、文本、音频。
- 管理心跳与断线。

### Session Manager

- 管理 session_id。
- 维护 listening / thinking / speaking 状态。
- 处理取消、超时、重连。

### Conversation Orchestrator

- 接收 ASR 文本。
- 加载角色设定。
- 调用 LLM。
- 生成 display_text 与 speak_text。
- 调用 TTS。

### ASR Adapter

- 将音频转成文本。
- MVP 可先做非流式音频识别。

### LLM Adapter

- 封装模型 API。
- 控制回复长度。
- 生成适合屏幕显示和语音播放的双文本。

### TTS Adapter

- 将 speak_text 转成音频。
- MVP 优先返回音频 URL 或完整音频。

### Device Registry

- 维护 device_id。
- 维护 device_token。
- 记录固件版本、在线状态、last_seen。

### Persona Config

- 管理角色名称、语气、回复长度、显示风格。

## 4. 云端阶段路线

| 阶段 | 目标 |
|---|---|
| Cloud P0 | Mock WebSocket Server，返回固定状态和文本 |
| Cloud P1 | 文本 LLM 服务，返回 display_text / speak_text |
| Cloud P2 | 非流式音频：上传音频 -> ASR -> LLM -> TTS |
| Cloud P3 | 流式音频与更自然的对话体验 |

## 5. 推荐技术栈

MVP 推荐：

```text
Python FastAPI
WebSocket
SQLite / PostgreSQL
Docker
```

后续可加入：

```text
Redis
对象存储
Metrics
Tracing
```

## 6. 与 v0.5 交互的关系

云端不控制页面跳转，只控制 AI Footer 状态与内容：

- `state=listening` -> Footer 显示 `LISTENING...`
- `state=thinking` -> Footer 显示 `THINKING...`
- `ai_text.display_text` -> Footer 显示或滚动 AI 回复。
- `audio_reply` -> AudioService 播放。

