# Pixel Soul Cloud API v0.5-interaction

## 1. HTTP API

### GET /v1/health

健康检查。

Response:

```json
{
  "status": "ok",
  "version": "0.5.0"
}
```

### POST /v1/device/register

设备注册。

Request:

```json
{
  "device_id": "pixel-soul-001",
  "firmware_version": "0.5.0"
}
```

Response:

```json
{
  "device_id": "pixel-soul-001",
  "device_token": "token_xxx"
}
```

### GET /v1/device/config

获取设备配置。

Response:

```json
{
  "persona_name": "Pixel Soul",
  "wake_word": "你好，小智",
  "display_text_max_chars": 40,
  "speak_text_max_chars": 100
}
```

## 2. WebSocket API

### WS /ws/v1/device/session

用于设备 AI 会话。

消息类型见：`docs/CLOUD_PROTOCOL.md`。

## 3. 安全要求

- ESP32 不保存第三方 AI API Key。
- 设备连接云端时应使用 device_id + token。
- 生产环境应启用 TLS。
- 云端应限制单设备请求频率。

