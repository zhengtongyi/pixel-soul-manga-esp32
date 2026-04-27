# Pixel Soul Cloud 协议 v0.5-interaction

## 1. 协议目标

Pixel Soul Cloud 通过 WebSocket 与 ESP32 设备通信，支持 AI Footer 状态更新、音频上传、文本返回、TTS 音频返回等能力。

v0.5 重点：

- 端侧不再显示独立 Chat 页面。
- 云端返回内容主要映射到底部 AI Footer。
- 云端必须提供适合 Footer 显示的 `display_text`。
- 云端可提供用于 TTS 的 `speak_text`。

## 2. 连接

WebSocket：

```text
/ws/v1/device/session
```

设备连接后发送：

```json
{
  "type": "hello",
  "device_id": "pixel-soul-001",
  "firmware_version": "0.5.0",
  "protocol_version": "1.0",
  "capabilities": {
    "display": "400x300_1bit",
    "ai_footer": true,
    "wake_word": true,
    "audio_in": true,
    "audio_out": true
  }
}
```

云端返回：

```json
{
  "type": "hello_ack",
  "session_id": "sess_abc123",
  "ai_status": "online",
  "server_time": 1730000000
}
```

## 3. AI 激活

设备通过 BOOT 长按或唤醒词打开 AI Footer 后发送：

```json
{
  "type": "chat_start",
  "session_id": "sess_abc123",
  "source": "button"
}
```

`source` 可选值：

```text
button
wake_word
```

唤醒词触发时：

```json
{
  "type": "chat_start",
  "session_id": "sess_abc123",
  "source": "wake_word",
  "wake_word": "你好，小智"
}
```

云端返回状态：

```json
{
  "type": "state",
  "state": "listening"
}
```

## 4. 状态消息

云端状态与端侧 Footer 映射：

| 云端 state | Footer 显示 |
|---|---|
| listening | `LISTENING...` |
| uploading | `UPLOADING...` |
| thinking | `THINKING...` |
| speaking | `SPEAKING...` 或 AI 文本 |
| done | 保持结果或自动收起 |
| error | `AI ERROR` / 错误摘要 |

状态消息格式：

```json
{
  "type": "state",
  "state": "thinking"
}
```

## 5. 音频上传

MVP P3 可采用非流式或准流式上传。

音频开始：

```json
{
  "type": "audio_start",
  "format": "pcm_s16le",
  "sample_rate": 16000,
  "channels": 1
}
```

随后发送 WebSocket binary 音频帧。

音频结束：

```json
{
  "type": "audio_end"
}
```

## 6. 用户文本

云端 ASR 完成后可返回：

```json
{
  "type": "user_text",
  "text": "会下雨吗？"
}
```

v0.5 端侧不要求在 Footer 中长期展示用户文本，但可用于调试或短暂提示。

## 7. AI 文本返回

云端必须返回 `display_text` 和 `speak_text`：

```json
{
  "type": "ai_text",
  "display_text": "记得带伞，可能会下雨。",
  "speak_text": "今天可能会下雨，出门记得带伞哦。"
}
```

字段约束：

| 字段 | 用途 | 建议限制 |
|---|---|---|
| display_text | 底部 Footer 显示 | ≤ 40 中文字符 |
| speak_text | TTS 播放 | ≤ 100 中文字符 |

若 `display_text` 超过设备可视宽度，端侧可截断、分段轮播或水平滚动。

## 8. TTS 音频返回

方式 A：返回音频 URL。

```json
{
  "type": "audio_reply_url",
  "format": "wav",
  "sample_rate": 16000,
  "url": "https://example.com/audio/sess_abc123.wav"
}
```

方式 B：WebSocket 音频帧。

```json
{
  "type": "audio_reply_start",
  "format": "pcm_s16le",
  "sample_rate": 16000,
  "channels": 1
}
```

随后发送 binary audio chunks，最后：

```json
{
  "type": "audio_reply_end"
}
```

MVP 建议优先方式 A 或完整音频返回，流式音频后置。

## 9. 错误消息

```json
{
  "type": "error",
  "code": "AI_TIMEOUT",
  "message": "云端响应超时",
  "display_text": "AI超时"
}
```

端侧 Footer 显示：

```text
AI超时
```

## 10. 取消/停止

AI Footer 激活时 BOOT 单击会取消会话：

```json
{
  "type": "chat_cancel",
  "session_id": "sess_abc123",
  "reason": "button_single_click"
}
```

BOOT 双击回 Home：

```json
{
  "type": "chat_cancel",
  "session_id": "sess_abc123",
  "reason": "home_double_click"
}
```

## 11. 心跳

```json
{
  "type": "ping",
  "timestamp": 1730000000
}
```

云端返回：

```json
{
  "type": "pong",
  "timestamp": 1730000000
}
```

