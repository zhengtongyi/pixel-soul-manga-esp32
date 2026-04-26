# Pixel Soul Cloud 端云协议

| 字段 | 内容 |
|---|---|
| 文档版本 | v0.4-cn |
| 状态 | 协议草案 |
| 通信对象 | ESP32 Device <-> Pixel Soul Cloud |
| 主要传输 | WebSocket + HTTPS |

## 1. 协议目标

协议目标是在 ESP32 与 Pixel Soul Cloud 之间建立稳定、可扩展的通信契约，使设备端 ChatController、AIService 和 CustomCloudAIClient 不依赖具体 ASR/LLM/TTS 服务商。

## 2. 连接方式

### WebSocket

```text
WS /v1/device/session
```

用于：设备会话、AI 状态、文本消息、音频帧、错误消息。

### HTTPS

```text
POST /v1/device/register
GET  /v1/device/config
GET  /v1/health
```

用于设备注册、配置获取和健康检查。

## 3. 通用消息结构

所有 JSON 控制消息应包含：

```json
{
  "type": "message_type",
  "request_id": "req_001",
  "session_id": "sess_abc123",
  "timestamp": 1730000000
}
```

`session_id` 在 hello 前可以为空。

## 4. 设备握手

设备连接 WebSocket 后发送：

```json
{
  "type": "hello",
  "device_id": "pixel-soul-001",
  "device_token": "device-token",
  "firmware_version": "0.1.0",
  "protocol_version": "1.0",
  "capabilities": {
    "audio_in": true,
    "audio_out": true,
    "display": "400x300_1bit",
    "buttons": ["KEY", "BOOT"]
  }
}
```

云端返回：

```json
{
  "type": "hello_ack",
  "session_id": "sess_abc123",
  "server_time": 1730000000,
  "ai_status": "online"
}
```

设备映射：`hello_ack` -> `APP_EVENT_AI_ONLINE`。

## 5. 心跳

设备发送：

```json
{
  "type": "ping"
}
```

云端返回：

```json
{
  "type": "pong",
  "server_time": 1730000000
}
```

## 6. 开始对话

设备发送：

```json
{
  "type": "chat_start",
  "session_id": "sess_abc123",
  "mode": "voice"
}
```

云端返回：

```json
{
  "type": "state",
  "state": "listening"
}
```

状态映射：

| 云端 state | 设备事件 |
|---|---|
| listening | `APP_EVENT_AI_LISTENING` |
| thinking | `APP_EVENT_AI_THINKING` |
| speaking | `APP_EVENT_AI_SPEAKING` |
| idle | 可回到 Chat IDLE |
| error | `APP_EVENT_AI_ERROR` |

## 7. 上传音频

非流式 MVP 建议：设备先发送音频元信息，再上传音频二进制帧。

开始：

```json
{
  "type": "audio_start",
  "format": "pcm_s16le",
  "sample_rate": 16000,
  "channels": 1
}
```

音频内容：WebSocket binary frame。

结束：

```json
{
  "type": "audio_end"
}
```

## 8. 用户文本

云端识别到用户文本后返回：

```json
{
  "type": "user_text",
  "text": "会下雨吗？"
}
```

设备映射：`APP_EVENT_AI_USER_TEXT`。

## 9. AI 文本

云端返回：

```json
{
  "type": "ai_text",
  "display_text": "记得带伞",
  "speak_text": "今天可能会下雨，出门记得带伞哦。"
}
```

设备映射：`APP_EVENT_AI_REPLY_TEXT`。

说明：

- `display_text` 用于 1bit 屏幕气泡，建议 8-16 个中文字符。
- `speak_text` 用于 TTS，建议 30-80 个中文字符。

## 10. 音频回复

### 方式 A：音频 URL

```json
{
  "type": "audio_reply_url",
  "format": "wav",
  "sample_rate": 16000,
  "url": "https://server/audio/sess_abc123.wav"
}
```

### 方式 B：WebSocket 二进制音频

开始：

```json
{
  "type": "audio_reply_start",
  "format": "pcm_s16le",
  "sample_rate": 16000,
  "channels": 1
}
```

随后发送 binary audio chunks。

结束：

```json
{
  "type": "audio_reply_end"
}
```

MVP 优先方式 A 或一次性完整音频，流式音频后置。

## 11. 打断与停止

设备可发送：

```json
{
  "type": "chat_interrupt"
}
```

或：

```json
{
  "type": "chat_stop"
}
```

云端应停止当前会话或停止音频生成。

## 12. 错误消息

云端错误：

```json
{
  "type": "error",
  "code": "AI_TIMEOUT",
  "message": "AI response timeout",
  "recoverable": true
}
```

设备映射：`APP_EVENT_AI_ERROR`。

## 13. 协议兼容策略

- 所有消息必须带 `type`。
- 未知 `type` 不应导致设备崩溃。
- 协议版本通过 `protocol_version` 管理。
- 设备端必须能处理 AI Offline、Timeout、Invalid Token、Unsupported Format 等错误。
