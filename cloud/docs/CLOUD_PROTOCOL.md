# Pixel Soul Cloud Device Protocol v0.4

本文定义 ESP32 设备与 `cloud/app` 的当前对接协议。v0.4 采用 `HTTP Health / Legacy REST + WebSocket Device Plane`：HTTP `8000` 保留 `/v1/health` 和旧 `/v1/device/audio` 回归，设备主链路使用 WS `8001` 的 `/v1/ws/device`。

旧 HTTP 非流式 `/v1/device/audio` 仍保留，但不再作为新设备主协议。

## 0. v0.4 主链路

```text
设备连接 ws://<cloud>:8001/v1/ws/device
-> device_hello/device_init
-> Cloud config_offer
-> 设备 config_ack 或 config_update
-> 设备整包 PCM 上行
-> Cloud ASR
-> Cloud pre_agent_router
-> Cloud Agent
-> Cloud reply_text_builder
-> Cloud sentence TTS
-> Cloud audio_normalizer 转 pcm_s16le/16k/mono
-> tts_chunk_begin metadata
-> WS binary PCM bytes
-> tts_chunk_end
-> tts_done
```

云端状态只表示云端任务阶段：

```text
idle
listening
transcribing
thinking
synthesizing
error
```

`speaking` 由设备侧维护。设备收到 `tts_chunk_begin` 或 binary PCM 后可以进入 `speaking`，播放完成后通过 `playback_done` 上报。

## 0.1 WS 连接与配置协商

设备连接后发送：

```json
{
  "type": "device_hello",
  "device_id": "pixel-soul-001",
  "config": {
    "audio_format": {
      "format": "pcm_s16le",
      "sample_rate": 16000,
      "channels": 1
    }
  }
}
```

`device_id` 可省略；云端会生成并登记到 `cloud/data/device_registry.jsonl`。

云端回复：

```json
{
  "type": "config_offer",
  "device_id": "pixel-soul-001",
  "data": {
    "audio": {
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
    },
    "idle_disconnect_seconds": 45
  }
}
```

设备接受发送 `config_ack`，不接受或希望调整发送 `config_update`。云端记录并继续用最新协商配置。

## 0.2 PCM 规则

当前上行音频为整包 PCM：

```text
format: pcm_s16le
sample_rate: 16000
channels: 1
bits_per_sample: 16
```

校验规则：

- 必须 sample 对齐：`pcm_bytes % (2 * channels) == 0`。
- 不要求 20ms 对齐。
- 非 20ms 整数倍只记录 `audio_tail_remainder_bytes`。
- 非 sample 对齐返回 `audio_invalid_alignment`。

后续实时流可以推荐 20ms/640 bytes，但云端应支持非 20ms chunk 并在内部 re-chunk。

## 0.3 TTS 下发

TTS 默认资源为 `modelscope-voxcpm2-demo`。语音克隆使用：

```text
reference_wav_path_input: audio_template.wav
prompt_text_input: 你好，小智，咋们明天去哪里玩啊
use_prompt_text: true
```

云端保存 TTS 原始 wav 到测试归档，随后通过 `ffmpeg` 转成设备目标 PCM。WS 下发顺序：

```json
{
  "type": "tts_chunk_begin",
  "device_id": "pixel-soul-001",
  "session_id": "sess_xxx",
  "turn_id": "turn_xxx",
  "data": {
    "seq": 1,
    "text": "好呀。",
    "audio_format": "pcm_s16le",
    "sample_rate": 16000,
    "channels": 1,
    "bits_per_sample": 16,
    "endian": "little",
    "duration_ms": 620,
    "bytes": 19840
  }
}
```

随后发送一帧 WS binary，内容是裸 PCM bytes，最后发送：

```json
{
  "type": "tts_chunk_end",
  "data": {
    "seq": 1,
    "bytes": 19840
  }
}
```

新 WS 协议不使用 `audio_url` 下发音频。

## 0.4 Warmup

WS 新连接建立后执行一次真实 `Agent -> TTS -> audio_normalizer` warmup。warmup 不下发设备播放，只记录 trace/timing。45 秒静默窗口内复用冷启动窗口，超过窗口的新连接重新 warmup。

## 1. 协议目标

一轮设备语音会话：

```text
设备打开 AI Footer
-> 设备录音
-> POST /v1/device/audio
-> Cloud ASR
-> Cloud Hermes Agent
-> Cloud 生成 reply_text
-> Cloud TTS
-> Cloud 返回 reply_text / audio_url / timing
-> 设备 Footer 显示 reply_text
-> 设备 AudioService 播放 audio_url
```

v1 优先保证链路闭环和错误兜底，不追求实时流式体验。

## 2. 协议原则

- 设备只上传完整音频，不上传实时音频帧。
- Cloud 只返回最终结果，不逐步推送状态。
- 文本统一使用 `reply_text`。
- `reply_text` 同时用于 Footer 显示和 TTS 合成。
- `agent_raw_text` 只用于 Cloud 归档，不默认返回设备。
- ASR 异常不调用 Hermes Agent。
- TTS 异常仍可返回 `reply_text`，但 `audio_url=null`。
- ESP32 不保存第三方 AI API Key。

## 3. 设备本地状态

HTTP v1 不推送中间状态，设备应在本地推进 Footer 状态：

| 设备动作 / Cloud 阶段 | Footer 建议显示 |
|---|---|
| BOOT 长按 / 唤醒词触发 | `LISTENING...` |
| 录音结束，开始上传 | `UPLOADING...` |
| 等待 HTTP 响应 | `THINKING...` |
| 收到 `reply_text` 和 `audio_url` | `SPEAKING...` 或 `AI: <reply_text>` |
| 播放结束 | 保持 `AI: <reply_text>` 或回默认 Footer |
| 失败但有 `reply_text` | 显示兜底 `reply_text` |
| 失败且无 `reply_text` | `AI ERROR` |

Cloud 内部状态与设备 UI 可按下表理解：

| Cloud pipeline state | 设备 UI 映射 |
|---|---|
| `received` | `UPLOADING` |
| `transcribing` | `THINKING` |
| `thinking` | `THINKING` |
| `synthesizing` | `SPEAKING` |
| `completed` | `RESULT` |
| `error` | `AI_ERROR` 或兜底 `RESULT` |
| `cancelled` | `IDLE` 或 `AI_ERROR` |

`speaking` 不是 Cloud v1 核心状态，因为设备拿到 `audio_url` 后才真正开始播放。

## 4. 请求协议

Endpoint:

```text
POST /v1/device/audio
```

真实设备使用 `multipart/form-data`：

```text
audio: 录音文件
metadata: JSON 字符串
```

`metadata`:

```json
{
  "user_id": "local-user",
  "device_id": "pixel-soul-001",
  "session_id": "sess_xxx",
  "request_id": "req_xxx",
  "source": "button",
  "audio_format": {
    "codec": "pcm_s16le",
    "sample_rate": 16000,
    "channels": 1
  }
}
```

`source` 可选值：

```text
button
wake_word
test
```

唤醒词触发时可附加：

```json
{
  "source": "wake_word",
  "wake_word": "你好，小智"
}
```

## 5. 本地测试协议

本地 mock client 可使用 JSON：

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

`audio_ref` 只用于本地测试。真实 ESP32 不传 `file://`。

## 6. 成功响应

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

设备必须把 `reply_text` 作为首要结果字段。`audio_url` 存在时再播放音频。

## 7. 错误响应

错误响应也可以携带可用的 `reply_text` 和 `audio_url`。设备不要因为 `ok=false` 就丢弃 `data.reply_text`。

### ASR 空文本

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
    "session_id": "sess_xxx",
    "asr_text": "",
    "reply_text": "没听清，可以再说一次吗？",
    "audio_url": "http://192.168.1.10:8000/outputs/trace_xxx_fallback.wav"
  }
}
```

### TTS 失败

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
    "reply_text": "好呀，你想查哪个城市的天气呢？",
    "audio_url": null
  }
}
```

## 8. `reply_text` 规则

`reply_text` 是设备唯一需要展示和播报的文本字段。

Cloud 生成策略：

- 默认通过 Agent Prompt 控制回复自然、简洁、有角色温度。
- Cloud 只做格式安全清洗。
- 不默认删除问候、语气词。
- 不默认取第一句。
- 不默认改写语义。
- 明显超长或结构异常时才进行 LLM 二次整理。

建议长度：

| 阈值 | 含义 |
|---|---|
| `<= 100` 中文字符 | 理想长度，直接返回 |
| `100 ~ 160` 中文字符 | 可接受，优先保留自然感 |
| `> 160` 中文字符 | 触发二次整理 |
| `> 220` 中文字符且整理失败 | 使用硬兜底 |

设备侧应具备 UTF-8 安全截断或滚动能力，以免 Footer 显示异常。

## 9. 兜底文案

建议 Cloud 使用以下默认兜底：

| phase | reply_text |
|---|---|
| `asr_empty` | `没听清，可以再说一次吗？` |
| `asr_error` | `语音识别失败了，请再试一次。` |
| `asr_timeout` | `识别有点慢，可以再说一次吗？` |
| `agent_error` | `我这边暂时有点问题，请稍后再试。` |
| `agent_timeout` | `我想得有点久了，可以再试一次吗？` |
| `tts_error` | `我已经生成回复，但语音合成失败了。` |
| `timeout` | `这次响应有点慢，请再试一次。` |
| `unknown_error` | `出了点小问题，请稍后再试。` |

## 10. 设备端处理规则

设备最小处理流程：

```text
录音完成
-> 上传 /v1/device/audio
-> 等待 response
-> 解析 data.reply_text
-> Footer 显示 reply_text
-> 如果 data.audio_url 存在，AudioService 播放
-> 如果 ok=false，根据 error.phase 标记错误或兜底结果
```

设备只需要理解：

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

## 11. 取消与重试

HTTP v1 先不要求单独取消接口。设备侧如果用户 BOOT 单击关闭 AI Footer：

- 可本地停止等待或忽略迟到响应。
- 后续可扩展 `POST /v1/device/session/cancel`。

`request_id` 用于后续幂等去重。v1 可先记录归档，不强制实现去重。

## 12. 与旧 WebSocket 草案的关系

旧草案中的 WebSocket 消息、`display_text`、`speak_text` 保留为后续扩展参考，不作为 `cloud/app` v1 默认设备协议。

兼容映射：

| 旧字段 / 消息 | v1 处理 |
|---|---|
| `display_text` | 合并为 `reply_text` |
| `speak_text` | 合并为 `reply_text` |
| `audio_reply_url.url` | `data.audio_url` |
| `state=thinking` | 设备本地等待 HTTP 时显示 `THINKING...` |
| WebSocket binary audio | 后续流式阶段再做 |
