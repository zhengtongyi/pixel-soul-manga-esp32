# Cloud 设计说明

本文档从 PRD 推导 Cloud 的业务需求。需求固定，实现可变。

## 1. 业务需求（从 PRD 提取，不可变）

PRD §5.2 定义了完整的 AI 会话流程：

```text
设备唤醒 → LISTENING → 录音 → UPLOADING → 上传音频
    → Cloud 处理
    → 设备 THINKING → 收到 display_text / speak_text / audio
    → SPEAKING → Footer 显示文本 + 播放 TTS
```

Cloud 处于"上传音频"和"返回结果"之间。以下是 PRD 要求 Cloud 必须提供的能力：

### R1 — 识别用户语音
PRD："用户说完 → 上传音频到 Pixel Soul Cloud"

Cloud 必须将设备上传的音频转为文字（ASR）。

### R2 — 理解并生成回复
PRD："Footer 显示 AI 回复文本"

Cloud 必须根据用户语音的文字内容，生成 AI 回复文本（Agent）。

### R3 — 文本转语音
PRD："AudioService 播放 TTS"

Cloud 必须将 AI 回复文本转为音频，格式为设备可播放的 PCM（TTS）。

### R4 — 返回屏幕显示文本
PRD："display_text：适合底部显示的短文本，不超过 40 个中文字符"

Cloud 必须返回一个适合 Footer 显示的短文本。

### R5 — 返回语音播报文本
PRD："speak_text：适合语音播报的完整文本，不超过 100 个中文字符"

Cloud 必须返回适合 TTS 播报的完整文本（可与 display_text 不同）。

### R6 — 逐句下发（长文本处理）
PRD §5.3："超长文本截断 → 分段轮播 → 水平滚动"

Cloud 应将长回复切分为短句，逐句下发音频，避免设备长时间等待。单句不超过 80 字符。

### R7 — 多轮对话上下文
PRD §5.2："结束后保持结果或自动收起"

一次唤醒内允许多轮对话，Cloud 需保持上下文记忆。

### R8 — 冷启动问候
PRD："BOOT 长按 / 唤醒词 → AI Footer 显示 LISTENING..."

首次唤醒时，Cloud 应在设备进入 LISTENING 前返回一句问候语和对应音频。

### R9 — 错误处理
PRD："AI ERROR / NET ERROR"

任何环节出错，Cloud 返回简洁错误信息，设备自行决定 UI 展示。

## 2. 当前实现状态

| 需求 | 状态 | 实现位置 |
|---|---|---|
| R1 语音转文字 | 已实现 | clients/asr_client |
| R2 生成回复 | 已实现 | clients/agent_client |
| R3 文本转语音 | 已实现 | clients/tts_client + audio_normalizer |
| R4 屏幕显示文本 | 未实现 | 当前只返回一个 text，设备自行截断 |
| R5 语音播报文本 | 部分实现 | 通过切句间接满足，但未区分 display/speak |
| R6 逐句下发 | 已实现 | voice_pipeline 内联切句逻辑 |
| R7 多轮对话 | 已实现 | agent_session_key（不下发设备） |
| R8 冷启动问候 | 已实现 | voice_pipeline.run_wake_turn |
| R9 错误处理 | 已实现 | ErrorEvent + 错误码体系 |

## 3. 硬约束

| # | 规则 | 来源 |
|---|---|---|
| 1 | `agent_session_key` 不下发设备、不进 WS JSON | 安全：记忆键不应暴露 |
| 2 | Cloud 不下发设备 UI 状态提示 | 分层：设备自行推导 UI |
| 3 | 主链路不含 `user_id`/`profile_id`/`guest_user_id` | 精简：本项目单用户 |
| 4 | Provider client 不感知 WebSocket、设备状态 | 分层：下层不依赖上层 |
| 5 | pipeline / provider 层不拼 WS JSON；`app.DeviceSession` 负责设备协议 JSON/binary 封装 | 分层：下层不依赖上层协议，app 层负责设备协议 |

## 4. 子文档索引

| 文档 | 内容 |
|---|---|
| [pipeline/voice_pipeline_业务需求.md](pipeline/voice_pipeline_业务需求.md) | VoicePipeline 业务职责和边界 |
| [pipeline/voice_pipeline_设计开发说明.md](pipeline/voice_pipeline_设计开发说明.md) | pipeline 层：依赖什么 SDU、产出什么 SDU、内部逻辑、约束 |
| [clients/CLIENT_OVERVIEW.md](clients/CLIENT_OVERVIEW.md) | clients 层总览 |
| [clients/asr_client/](clients/asr_client/) | ASR client |
| [clients/agent_client/](clients/agent_client/) | Agent client |
| [clients/tts_client/](clients/tts_client/) | TTS client |
