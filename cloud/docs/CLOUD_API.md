# Pixel Soul Cloud API v0.4

本文定义 `cloud/app` 阶段面向 ESP32 设备和本地测试工具的 API。v0.4 的设备主链路为 WebSocket Device Plane，HTTP API 只保留健康检查、配置查询和旧 REST 回归。

```text
HTTP 8000:
  GET  /v1/health
  GET  /v1/device/config
  POST /v1/device/audio        legacy regression

WS 8001:
  GET /v1/ws/device            device main protocol
  GET /v1/ws/media             compatibility alias
```

旧 HTTP 非流式接口仍可跑通 `ASR -> Agent -> reply_text -> TTS`，但新设备音频下发不再使用 `audio_url`，而是 WS `tts_chunk_begin -> binary PCM -> tts_chunk_end`。

## 1. API 边界

v1 Cloud 是设备侧的统一智能网关：

```text
ESP32 / local mock client
  -> Pixel Soul Cloud WS Device Plane
  -> ASR
  -> Hermes Agent
  -> reply_text_builder
  -> TTS
  -> audio_normalizer
  -> reply_text + PCM binary + timing
```

ESP32 不直接访问第三方 ASR、LLM、TTS 服务，也不保存第三方 API Key。

## 2. 认证与部署约束

v1 开发阶段可以先使用本地 mock client 和测试设备白名单。只要 API 暴露到局域网或公网，至少应启用以下最小保护：

- `device_id` 白名单。
- 可选 `X-Device-Token` 或 `Authorization: Bearer <device_token>`。
- 单设备请求频率限制。
- 生产环境使用 HTTPS。

复杂鉴权、多设备协同和云端主动推送不属于 v1 必做范围。

## 3. GET /v1/health

健康检查。

### Response 200

```json
{
  "ok": true,
  "status": "ok",
  "version": "1.0.0",
  "service": "pixel-soul-cloud"
}
```

## 4. GET /v1/device/config

获取设备侧可缓存的轻量配置。v0.4 的正式协商发生在 WS `config_offer/config_ack/config_update`，HTTP config 主要用于启动前探测和兼容。

### Query

| 参数 | 必填 | 说明 |
|---|---:|---|
| `device_id` | 是 | 设备 ID |

### Response 200

```json
{
  "ok": true,
  "data": {
    "device_id": "pixel-soul-001",
    "persona_name": "Pixel Soul",
    "wake_word": "你好，小智",
    "reply_text_soft_limit": 100,
    "reply_text_rewrite_trigger": 160,
    "audio_format": {
      "format": "pcm_s16le",
      "sample_rate": 16000,
      "channels": 1,
      "bits_per_sample": 16,
      "endian": "little",
      "frame_ms": 20,
      "frame_bytes": 640,
      "requires_frame_alignment": false,
      "requires_sample_alignment": true
    },
    "transport": {
      "ws_device_path": "/v1/ws/device",
      "binary_downlink": true,
      "audio_url_downlink": false
    }
  }
}
```

## 5. POST /v1/device/audio

设备语音会话入口。v1 采用完整音频上传、完整结果返回。

### 5.1 真实设备请求

Content-Type:

```text
multipart/form-data
```

字段：

| 字段 | 必填 | 类型 | 说明 |
|---|---:|---|---|
| `audio` | 是 | file | 录音文件或 PCM/WAV 音频 |
| `metadata` | 是 | JSON string | 请求元数据 |

`metadata` 示例：

```json
{
  "user_id": "local-user",
  "device_id": "pixel-soul-001",
  "session_id": "sess_xxx",
  "request_id": "req_xxx",
  "source": "wake_word",
  "audio_format": {
    "codec": "pcm_s16le",
    "sample_rate": 16000,
    "channels": 1
  }
}
```

字段说明：

| 字段 | 说明 |
|---|---|
| `user_id` | 当前用户，v1 可固定为 `local-user` |
| `device_id` | 当前设备 |
| `session_id` | 当前会话，可为空；为空时由 Cloud 创建 |
| `request_id` | 设备侧生成，用于日志关联和后续幂等去重 |
| `source` | `button` / `wake_word` / `test` |
| `audio_format` | 设备声明的输入音频格式 |

### 5.2 本地测试请求

本地测试可使用 JSON 模式，便于 mock client 直接引用测试音频。

Content-Type:

```text
application/json
```

Request:

```json
{
  "user_id": "local-user",
  "device_id": "pixel-soul-001",
  "session_id": "sess_xxx",
  "request_id": "req_xxx",
  "audio_ref": "file:///absolute/path/to/input.wav",
  "metadata": {
    "source": "test"
  }
}
```

`audio_ref` 只允许用于本地测试或已上传文件引用。真实 ESP32 不应把 `file://` 路径传给 Cloud。

### 5.3 成功响应

```json
{
  "ok": true,
  "trace_id": "trace_xxx",
  "status": "completed",
  "data": {
    "user_id": "local-user",
    "device_id": "pixel-soul-001",
    "session_id": "sess_xxx",
    "hermes_session_id": "hermes_xxx",
    "request_id": "req_xxx",
    "asr_text": "明天天气怎么样",
    "reply_text": "好呀，你想查哪个城市的天气呢？",
    "audio_url": "http://192.168.1.10:8000/outputs/trace_xxx.wav",
    "audio_meta": {
      "format": "wav",
      "sample_rate": 16000,
      "channels": 1,
      "duration_ms": 2300
    },
    "timing_ms": {
      "upload": 120,
      "asr": 980,
      "agent": 2100,
      "reply_build_ms": 8,
      "tts": 850,
      "total": 4058
    }
  }
}
```

`audio_url` 必须是设备可访问的 URL。不要在实机响应中返回 Cloud 进程本机视角的 `localhost` URL。

### 5.4 ASR 异常但有兜底回复

ASR 空文本、失败或超时时不调用 Hermes Agent，避免污染 Agent session。Cloud 直接生成兜底 `reply_text`，并尽量为兜底句合成 TTS。

```json
{
  "ok": false,
  "trace_id": "trace_xxx",
  "status": "error",
  "error": {
    "phase": "asr_empty",
    "code": "ASR_EMPTY_TEXT",
    "message": "ASR returned empty text",
    "retryable": true
  },
  "data": {
    "user_id": "local-user",
    "device_id": "pixel-soul-001",
    "session_id": "sess_xxx",
    "request_id": "req_xxx",
    "asr_text": "",
    "reply_text": "没听清，可以再说一次吗？",
    "audio_url": "http://192.168.1.10:8000/outputs/trace_xxx_fallback.wav",
    "timing_ms": {
      "asr": 820,
      "reply_build_ms": 1,
      "tts": 600,
      "total": 1421
    }
  }
}
```

### 5.5 TTS 失败

TTS 失败时仍返回 `reply_text`，`audio_url` 为 `null`。设备只显示文本，不播放音频。

```json
{
  "ok": false,
  "trace_id": "trace_xxx",
  "status": "error",
  "error": {
    "phase": "tts_error",
    "code": "TTS_FAILED",
    "message": "TTS synthesis failed",
    "retryable": true
  },
  "data": {
    "session_id": "sess_xxx",
    "asr_text": "明天天气怎么样",
    "reply_text": "好呀，你想查哪个城市的天气呢？",
    "audio_url": null,
    "timing_ms": {
      "asr": 900,
      "agent": 1800,
      "reply_build_ms": 6,
      "tts": 1000,
      "total": 3706
    }
  }
}
```

## 6. 错误模型

所有错误响应尽量保持同一外层结构。

```json
{
  "ok": false,
  "trace_id": "trace_xxx",
  "status": "error",
  "error": {
    "phase": "agent_timeout",
    "code": "AGENT_TIMEOUT",
    "message": "Hermes Agent timeout",
    "retryable": true
  },
  "data": {
    "reply_text": "我想得有点久了，可以再试一次吗？",
    "audio_url": null
  }
}
```

建议 `phase`：

| phase | 说明 | 是否调用 Agent |
|---|---|---:|
| `asr_empty` | ASR 返回空文本 | 否 |
| `asr_error` | ASR 失败 | 否 |
| `asr_timeout` | ASR 超时 | 否 |
| `agent_error` | Agent 调用失败 | 是 |
| `agent_timeout` | Agent 超时 | 是 |
| `reply_build_error` | 回复标准化失败 | 是 |
| `tts_error` | TTS 失败 | 是 |
| `timeout` | 总链路超时 | 视阶段而定 |
| `unknown_error` | 未分类错误 | 视阶段而定 |

## 7. 设备端最小解析字段

ESP32 v1 只需要理解：

```text
ok
status
data.session_id
data.reply_text
data.audio_url
data.audio_meta
error.phase
error.code
data.timing_ms.total
```

设备规则：

- 有 `reply_text`：Footer 显示。
- 有 `audio_url`：交给 `AudioService` 下载并播放。
- 无 `audio_url`：只显示，不播放。
- `ok=false`：可根据 `error.phase` 显示错误状态，但不应丢弃可用的 `reply_text`。

## 8. 测试归档

公共归档模块默认日志根目录：

```text
cloud/common/logs/
```

本会话设备侧测试归档默认写入：

```text
cloud/tests/app_test/
```

每轮生成一个带时间戳的 trace 目录：

```text
20260507_234333_716984_env-streaming-latency-f8a85cd7/
  input.wav
  request.json
  response.json
  asr.txt
  agent_raw.txt
  reply_text.txt
  reply_transform.json
  timing.json
  events.jsonl
  hermes_session_import.json
  hermes_session.jsonl
  summary.md
```

`hermes_session.jsonl` 只能保存 Hermes export 导出的真实 JSONL 会话记录。若当前链路是 mock，或没有找到对应 `hermes_session_id` 的真实导出，归档只写 `hermes_session_missing.json` / `agent_session_ref.json`，不得写引用式假的 `hermes_session.jsonl`。
