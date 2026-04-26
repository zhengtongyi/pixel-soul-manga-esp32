# Pixel Soul Cloud API 草案

| 字段 | 内容 |
|---|---|
| 文档版本 | v0.4-cn |
| 状态 | API 草案 |
| 后端建议 | FastAPI + WebSocket + SQLite/PostgreSQL |

## 1. API 总览

| 方法 | 路径 | 作用 |
|---|---|---|
| GET | `/v1/health` | 健康检查 |
| POST | `/v1/device/register` | 设备注册 |
| GET | `/v1/device/config` | 获取设备配置 |
| WS | `/v1/device/session` | 设备 AI 会话 |

## 2. 健康检查

```http
GET /v1/health
```

响应：

```json
{
  "status": "ok",
  "version": "0.1.0"
}
```

## 3. 设备注册

```http
POST /v1/device/register
```

请求：

```json
{
  "device_id": "pixel-soul-001",
  "firmware_version": "0.1.0",
  "hardware": "esp32-s3-rlcd-4.2"
}
```

响应：

```json
{
  "device_id": "pixel-soul-001",
  "device_token": "generated-token",
  "registered": true
}
```

## 4. 获取配置

```http
GET /v1/device/config?device_id=pixel-soul-001
```

Header：

```text
Authorization: Bearer <device_token>
```

响应：

```json
{
  "device_id": "pixel-soul-001",
  "persona": {
    "name": "Pixel Soul",
    "style": "温柔、简短、有一点漫画感",
    "max_display_chars": 16,
    "max_speak_chars": 80
  },
  "features": {
    "voice_chat": true,
    "memory": false
  }
}
```

## 5. WebSocket 会话

```text
WS /v1/device/session
```

设备连接后必须先发送 `hello`。服务器完成鉴权后返回 `hello_ack`。

WebSocket 支持：

- JSON 控制消息。
- 二进制音频帧。
- 云端状态事件。
- AI 文本和音频回复。

详细消息见 `docs/CLOUD_PROTOCOL.md`。

## 6. 错误响应

HTTP 错误响应：

```json
{
  "error": {
    "code": "INVALID_TOKEN",
    "message": "Invalid device token"
  }
}
```

WebSocket 错误消息：

```json
{
  "type": "error",
  "code": "AI_TIMEOUT",
  "message": "AI response timeout",
  "recoverable": true
}
```

## 7. MVP 实现建议

Cloud P0 只需要实现：

- `/v1/health`
- `/v1/device/session`
- hello / hello_ack
- chat_start
- state: listening / thinking / speaking
- 固定 user_text / ai_text

Cloud P1 再实现文本 LLM。Cloud P2 再实现非流式音频。
