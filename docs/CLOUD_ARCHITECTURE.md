# Pixel Soul Cloud 云端架构

| 字段 | 内容 |
|---|---|
| 文档版本 | v0.4-cn |
| 状态 | 中文云端架构基线 |
| 产品 | Pixel Soul Manga |
| 范围 | 自研云端 AI 后端 |

## 1. 目标

Pixel Soul Manga 不以小智作为目标 AI 后端。设备端保留 `AIClient` 抽象，真实实现目标为 `CustomCloudAIClient`，后端由自研 **Pixel Soul Cloud** 提供。

云端负责将第三方 AI API Key、Prompt 编排、ASR/LLM/TTS 适配、设备认证、日志和未来记忆能力从 ESP32 固件中剥离出来，保证设备端稳定和安全。

## 2. 设计目标

1. 保持 ESP32 固件简单、稳定、低耦合。
2. 避免在设备端保存第三方 AI API Key。
3. 设备与云端之间只暴露一个稳定协议。
4. ASR、LLM、TTS 服务商可替换，固件不需要改动。
5. 支持 Cloud P0 Mock、Cloud P1 文本 LLM、Cloud P2 非流式语音、Cloud P3 流式语音。
6. 回复内容适配 400×300 1bit 小屏。
7. 保持设备端 `APP_EVENT_AI_*` 事件契约不变。

## 3. 总体架构

```text
ESP32 Device
  ChatController
  AIService
  CustomCloudAIClient
  AudioService
      |
      | WebSocket + HTTPS
      v
Pixel Soul Cloud
  Cloud Gateway
  Session Manager
  Conversation Orchestrator
  ASR Adapter
  LLM Adapter
  TTS Adapter
  Device Registry
  Persona Config
  Logs / Metrics
  Persistence Layer
```

## 4. 模块职责

### 4.1 Cloud Gateway

- 接收设备 WebSocket 连接。
- 校验 `device_id` 与 `device_token`。
- 管理心跳、断线和重连。
- 接收 JSON 控制消息和二进制音频帧。
- 向设备发送状态、文本、错误和音频响应。
- 执行基础限流和请求大小限制。

### 4.2 Session Manager

- 创建和维护 `session_id`。
- 维护设备当前对话状态。
- 管理状态流转：`idle -> listening -> thinking -> speaking -> idle`。
- 处理超时、打断、取消、重连。
- 向 Gateway 输出标准化会话事件。

### 4.3 Conversation Orchestrator

- 接收 ASR final 文本或文本输入。
- 加载设备角色设定与回复约束。
- 构建 Prompt 和上下文。
- 调用 LLM Adapter。
- 生成两个输出：
  - `display_text`：屏幕短文本，建议 8-16 个中文字符。
  - `speak_text`：TTS 播放文本，建议 30-80 个中文字符。
- 调用 TTS Adapter。
- 将文本和音频结果返回 Session Manager。

### 4.4 ASR Adapter

- 接收音频片段或音频流。
- 输出 partial / final 识别文本。
- 对上层隐藏具体 ASR 服务商差异。

Cloud P2 先采用非流式 ASR：设备录一段，云端识别一次。

### 4.5 LLM Adapter

- 封装模型 API 调用。
- 控制输出长度、风格和安全边界。
- 处理失败重试、超时和错误映射。
- 对 Orchestrator 提供统一接口。

### 4.6 TTS Adapter

- 将 `speak_text` 转换成 ESP32 可播放音频。
- Cloud P2 可先返回完整 WAV / PCM 文件或 URL。
- Cloud P3 再实现流式 TTS。

### 4.7 Device Registry

管理设备身份：

- device_id
- device_token
- firmware_version
- created_at
- last_seen_at
- online 状态

### 4.8 Persona Config

管理角色人格与回复约束：

```json
{
  "persona_name": "Pixel Soul",
  "style": "温柔、简短、有一点漫画感",
  "max_display_chars": 16,
  "max_speak_chars": 80
}
```

### 4.9 Persistence Layer

初期可以使用 SQLite；后续可迁移 PostgreSQL。

存储内容：设备注册信息、角色配置、会话日志、错误日志、指标数据。

## 5. 云端技术栈建议

MVP 推荐：

```text
Python FastAPI
Uvicorn
WebSocket
SQLite / PostgreSQL
Docker
```

理由：开发效率高，AI/音频生态好，适合个人项目快速落地。

## 6. 云端分阶段

| 阶段 | 目标 | 说明 |
|---|---|---|
| Cloud P0 | Mock WebSocket Server | 返回固定状态和文本，验证端云协议 |
| Cloud P1 | 文本 LLM | 支持文本输入输出，调试 Prompt 和角色人格 |
| Cloud P2 | 非流式语音 | 录音上传 -> ASR -> LLM -> TTS -> 音频返回 |
| Cloud P3 | 流式语音 | 边录边传、流式 ASR、流式 LLM、流式 TTS |

## 7. 设备端适配

设备端不需要推翻当前架构，只需要实现：

```text
AIService
  ├── MockAIClient
  └── CustomCloudAIClient
```

`CustomCloudAIClient` 负责：WebSocket 连接、hello/heartbeat、chat_start/chat_stop、音频上传、JSON 事件解析、音频接收、转换为 `APP_EVENT_AI_*`。

## 8. 安全原则

- 第三方 AI API Key 不进入固件。
- 设备使用 `device_id + device_token` 鉴权。
- 云端必须限制音频大小、连接时长和请求频率。
- 日志中避免存储敏感密钥。

## 9. 架构结论

自研 Pixel Soul Cloud 能提升项目含金量，使项目从“设备端 AI 接入”升级为“端云协同 AI 系统”。但云端必须分阶段实现，Cloud P0 只验证协议，不直接挑战完整语音链路。
