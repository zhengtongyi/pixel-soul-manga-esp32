# Pixel Soul Cloud Architecture v0.4

本文定义 `cloud/app` 阶段的当前云端架构基线。`cloud/docs/development_plan.md` 视为实际 cloud 架构草图/草案，本文在其基础上收敛为设备侧对接时优先阅读的架构说明。

v0.4 的外部设备协议切换为 `HTTP Health + WebSocket Device Plane`。HTTP `8000` 保留 health、config 和旧 `/v1/device/audio` 回归；WS `8001` 的 `/v1/ws/device` 是新设备主链路。当前仍采用整包 PCM 上行，TTS 下行使用 `tts_chunk_begin -> WS binary PCM -> tts_chunk_end`。

## 1. 云端定位

Pixel Soul Cloud 是 ESP32 设备的统一智能网关，负责：

- 接收设备完整 PCM 录音或本地 mock 输入。
- 调用 ASR 资源生成 `asr_text`。
- 调用 Agent 资源生成原始回复。
- 标准化为设备可显示、可播报的 `reply_text`。
- 调用 TTS 资源生成原始 wav，归档后用 `audio_normalizer` 转为设备 PCM。
- 通过 WS binary 下发 `pcm_s16le / 16000Hz / mono` 音频。
- 管理 `device_id`、`session_id`、`trace_id`、`hermes_session_id`。
- 对 ASR、Agent、TTS 异常做结构化兜底。

ESP32 只负责录音、WS 收发、Footer 显示和 PCM 播放，不直接持有第三方 AI API Key。

## 2. 整体架构图

```text
┌─────────────────────────────────────────────────────────────────────┐
│                         Device / Client                             │
│                                                                     │
│  ESP32 CustomCloudAIClient / local mock client / debug console      │
│  - WS /v1/ws/device                                                 │
│  - device_hello / config_ack / PCM 上传                             │
│  - 显示 reply_text                                                  │
│  - 播放 WS binary PCM                                               │
└───────────────────────────────┬─────────────────────────────────────┘
                                │ WS v0.4 / HTTP legacy
                                ▼
┌─────────────────────────────────────────────────────────────────────┐
│                         App Gateway (cloud/app)                     │
│                                                                     │
│  - /v1/health                                                       │
│  - /v1/device/config                                                │
│  - /v1/device/audio legacy                                          │
│  - /v1/ws/device, /v1/ws/media alias                                │
│  - config_offer / config_ack / config_update                        │
│  - 文本事件 + WS binary PCM 下发                                    │
└───────────────────────────────┬─────────────────────────────────────┘
                                │ 调用 SessionManager
                                ▼
┌─────────────────────────────────────────────────────────────────────┐
│                       Session Layer (cloud/session)                 │
│                                                                     │
│  SessionManager                                                     │
│  - 参数校验 / trace_id / session_id                                 │
│  - 按 device_id 分发 DeviceSession                                  │
│  - 同设备新请求取消旧任务                                           │
│  - cancel_device / device_status / cleanup_idle                     │
│                                                                     │
│  DeviceSession                                                      │
│  - 每个活跃设备一个执行单元                                         │
│  - per-device Lock，设备间隔离                                      │
│  - run_text: Agent                                                  │
│  - run_audio: ASR -> Agent -> TTS                                   │
│  - run_audio_streaming: ASR -> Agent streaming -> sentence TTS       │
│  - 状态：idle / transcribing / thinking / synthesizing / completed  │
└───────────────────────────────┬─────────────────────────────────────┘
                                │ 只依赖语言级 Client 接口
                                ▼
┌─────────────────────────────────────────────────────────────────────┐
│                    Capability Clients (cloud/clients)               │
│                                                                     │
│  AsrClient          AgentClient              TtsClient              │
│  - transcribe       - run / run_streaming    - synthesize           │
│  - mock             - hermes                 - mock                 │
│  - openai_chat      - openclaw               - http_json            │
│  - gradio/qwen3     - mock                   - dashscope/gradio/ws  │
│                                                                     │
│  clients/resource_config.py / agent_client/resolver.py              │
│  - 读取 cloud/configs/resources.json                                │
│  - 解析 resource_id / backend / protocol / url / model / timeout    │
└───────────────┬──────────────────────┬──────────────────────┬──────┘
                │                      │                      │
                │ ASR Resource         │ Agent Resource       │ TTS Resource
                ▼                      ▼                      ▼
┌─────────────────────────┐  ┌───────────────────────────────┐  ┌─────────────────────────┐
│ ASR Provider / Resource │  │ Backend Agent Service          │  │ TTS Provider / Resource │
│                         │  │                               │  │                         │
│ mock://asr/transcribe   │  │ Hermes Gateway / OpenClaw /    │  │ mock://tts/synthesize   │
│ DashScope OpenAI Chat   │  │ mock agent                     │  │ DashScope multimodal    │
│ Gradio ASR demos        │  │                               │  │ HTTP JSON TTS service   │
│                         │  │ 管理 prompt / context / memory │  │ Gradio / realtime WS    │
└─────────────────────────┘  └───────────────┬───────────────┘  └─────────────────────────┘
                                             │
                                             ▼
                                ┌─────────────────────────┐
                                │      LLM Model API      │
                                │                         │
                                │  deepseek / qwen /      │
                                │  gemini / compatible    │
                                │                         │
                                │  仅后端 Agent 使用      │
                                └─────────────────────────┘
```

关键约束：

- Session 层不直接 import ASR/Agent/TTS request adapter。
- Session 层不直接调用 LLM，也不读取模型供应商配置。
- ASR/TTS/Agent 的切换优先通过 `cloud/configs/resources.json` 完成。
- Hermes/OpenClaw/其他 Agent Service 管理 prompt、上下文、记忆和工具策略。
- `AgentClient` 只做资源解析、请求转换、直连调用和错误归一。

## 3. 当前实际目录边界

```text
cloud/
  app/
    开发计划                         # 当前设备闭环计划
  docs/
    CLOUD_API.md
    CLOUD_ARCHITECTURE.md
    CLOUD_PROTOCOL.md
    development_plan.md              # 实际 cloud 架构草图/草案
  configs/
    resources.json                    # ASR / Agent / TTS 资源注册表
  clients/
    resource_config.py
    env_config.py
    asr_client/
      client.py
      config.py
      requests/
        mock_request.py
        openai_chat_request.py
        gradio_asr_request.py
        qwen3_gradio_request.py
    agent_client/
      client.py
      config.py
      resolver.py
      requests/
        hermes_request.py
        openclaw_request.py
        mock_request.py
    tts_client/
      client.py
      config.py
      requests/
        mock_request.py
        http_json_request.py
        dashscope_multimodal_request.py
        dashscope_realtime_ws_request.py
        gradio_tts_request.py
        mcp_streamable_http_request.py
  session/
    session_manager.py
    device_session.py
    types.py
    session_architecture.md
  tests/
    test_session_manager.py
    test_session_audio.py
    test_agent_client.py
    test_asr_client.py
    test_tts_client.py
    ...
```

## 4. 分层说明

### Layer 6: App Gateway

当前 v1 要补齐的入口层，面向 ESP32 和本地 mock client。

职责：

- 暴露 `/v1/device/audio`。
- 支持真实设备 `multipart/form-data`。
- 支持本地测试 JSON `audio_ref`。
- 解析设备 metadata。
- 将设备请求转换为 `SessionAudioRequest`。
- 将 Session 结果转换为设备响应：`reply_text`、`audio_url`、`error.phase`、`timing_ms`。

入口层不直接调用 DashScope、Hermes、TTS provider，只调用 Session 层。

### Layer 5: Session 会话管理层

当前已有核心实现：`SessionManager` + `DeviceSession`。

`SessionManager`：

- 持有 `agent_client`、`asr_client`、`tts_client`。
- 校验请求。
- 生成 `trace_id`。
- 使用传入或自动生成的 `session_id`。
- 按 `device_id` 获取或创建 `DeviceSession`。
- 同设备新请求自动取消旧任务。
- 支持设备状态查询和闲置回收。

`DeviceSession`：

- 每个设备一个执行单元。
- 同设备用 lock 串行，避免上下文串线。
- 不同设备可并行。
- 音频模式执行 `ASR -> Agent -> TTS`。
- 文本模式执行 `Agent`。
- 支持取消检查点和部分结果返回。

### Layer 4: Capability Clients 与 ResourceResolver

`AsrClient`、`AgentClient`、`TtsClient` 是 Session 层唯一可见的能力接口。

资源解析规则：

```text
resource_id 未指定 -> 使用 resources.<type>.default
resource_id 已指定 -> 使用 resources.<type>.items[resource_id]
解析失败 -> 标准资源错误
调用失败 -> 标准调用错误
```

当前资源注册表位于：

```text
cloud/configs/resources.json
```

资源类型：

- `asr`: mock、DashScope OpenAI Chat、Gradio/Qwen3 ASR。
- `agent`: Hermes、OpenClaw、mock。
- `tts`: mock、DashScope multimodal、HTTP JSON、Gradio、MCP streamable HTTP、realtime WebSocket。

### Layer 3: Request Adapters

request adapter 只存在于各 client 内部，负责把项目统一请求转成具体后端协议：

- `hermes_request.py`: OpenAI Chat 兼容格式直连 Hermes Gateway。
- `openclaw_request.py`: 预留 OpenClaw 后端。
- `mock_request.py`: 单测和 smoke test。
- `openai_chat_request.py`: DashScope ASR OpenAI Chat 兼容格式。
- `dashscope_multimodal_request.py`: DashScope TTS。
- `gradio_*_request.py`: ModelScope/Gradio 演示资源。

Session 层不得直接 import 这些 adapter。

### Layer 2: Config / Error / Trace

当前基础设施分散在 `cloud/clients/*config.py`、`cloud/clients/resource_config.py`、`cloud/session/types.py` 等模块中。

职责：

- 读取环境变量和 `resources.json`。
- 标准化 request/response dataclass。
- 标准化 `success_envelope` / `error_envelope`。
- 传递 `trace_id`。
- 记录 timing。

后续可再收敛成 `shared/config`、`shared/errors`、`shared/logging`。

### Layer 1: Tests / Mock

当前测试覆盖位于 `cloud/tests/`。

重点：

- ResourceResolver 配置解析。
- AgentClient request adapter。
- ASR/TTS client。
- Session 文本/音频闭环。
- 设备隔离、取消、错误分支。

标准命令：

```text
python3 -m unittest discover -s cloud/tests
```

## 5. 设备 v1 闭环数据流

```text
ESP32 / mock client
  -> POST /v1/device/audio
  -> App Gateway 解析 audio + metadata
  -> SessionAudioRequest
  -> SessionManager.handle_audio
  -> DeviceSession.run_audio
  -> AsrClient.transcribe(audio_ref)
  -> AgentClient.run(asr_text)
  -> reply_text_builder(agent_summary)
  -> TtsClient.synthesize(reply_text)
  -> SessionAudioData
  -> App Gateway 映射为设备响应
  -> ESP32 Footer 显示 reply_text
  -> ESP32 AudioService 播放 audio_url
```

当前 `DeviceSession.run_audio` 返回字段以 session 内部语义为主：

```text
asr_text
agent_summary
tts_audio_url
tts_format
timing_ms
```

App Gateway 需要映射为设备协议字段：

```text
agent_summary -> reply_text
tts_audio_url -> audio_url
tts_format -> audio_meta.format
```

如果后续新增 `reply_text_builder` 模块，应放在 Session 返回设备响应之前，或作为 `DeviceSession` 中 Agent 之后、TTS 之前的标准化步骤。

## 6. 文本模式数据流

```text
debug client / future device text mode
  -> App Gateway text endpoint
  -> SessionTextRequest
  -> SessionManager.handle_text
  -> DeviceSession.run_text
  -> AgentClient.run(task)
  -> SessionTextData.summary
```

文本模式用于先验证 Agent 和 session 连续性，也可作为设备端无音频调试入口。

## 7. Session 状态机

```text
idle
  -> transcribing      # 音频模式 ASR
  -> thinking          # Agent
  -> synthesizing      # TTS
  -> completed

任意执行阶段:
  -> cancelling
  -> idle
```

设备 UI 映射：

| Session / Pipeline 状态 | Footer 建议显示 |
|---|---|
| `transcribing` | `THINKING...` |
| `thinking` | `THINKING...` |
| `synthesizing` | `SPEAKING...` |
| `completed` | `AI: <reply_text>` |
| `cancelling` | 回默认 Footer 或 `AI ERROR` |

`LISTENING...` 和 `UPLOADING...` 是设备本地阶段，不依赖 Cloud 推送。

## 8. 会话连续性与 Hermes ID

项目侧 `session_id` 由设备传入或 SessionManager 自动生成。调用 Hermes 时由 request adapter 生成稳定 Hermes session：

```text
X-Hermes-Session-Id = sha256(user_id + ":" + device_id + ":" + session_id)
```

含义：

- `session_id` 是 Pixel Soul Cloud 的会话概念。
- `X-Hermes-Session-Id` 是后端 Hermes Gateway 使用的会话键。
- 同一个 `user_id/device_id/session_id` 可延续多轮 Agent 上下文。
- 不同设备和用户不会共享 Hermes 上下文。

## 9. 错误与兜底策略

当前 Session 层错误码：

| 错误码 | 触发条件 | 设备协议映射 |
|---|---|---|
| `INVALID_REQUEST` | 必填字段为空 | `error.phase=invalid_request` |
| `MISSING_RESOURCE` | ASR/TTS client 未注入 | `error.phase=resource_missing` |
| `DEVICE_BUSY` | 同设备锁占用 | `error.phase=device_busy` |
| `ASR_FAILED` | ASR 调用失败或空文本 | `error.phase=asr_error/asr_empty` |
| `AGENT_TIMEOUT` | Agent 超时 | `error.phase=agent_timeout` |
| `AGENT_RUN_FAILED` | Agent 调用失败 | `error.phase=agent_error` |
| `TTS_FAILED` | TTS 调用失败 | `error.phase=tts_error` |

设备 v1 响应应尽量携带可显示的 `reply_text`：

- ASR 异常：不调用 Agent，使用兜底 `reply_text`，尽量 TTS。
- Agent 异常：使用 Agent 兜底 `reply_text`，尽量 TTS。
- TTS 异常：返回 `reply_text`，`audio_url=null`。

## 10. `reply_text_builder` 位置

`development_plan.md` 和设备 v1 计划要求新增 `reply_text_builder`：

```text
agent_raw_text + phase -> reply_text
```

在当前实现中，`DeviceSession.run_audio` 的 `agent_summary` 等价于 Agent 原始可播报回复。为了对齐设备协议，推荐下一步把 `reply_text_builder` 接在：

```text
AgentClient.run -> agent_summary -> reply_text_builder -> TtsClient.synthesize(reply_text)
```

职责：

- 清理 Markdown、代码块、URL、tool_call 痕迹、`<think>`。
- 保留自然语气和角色温度。
- 异常 phase 直接返回兜底句。
- 超长或结构异常时才触发 LLM 二次整理。
- 输出 `reply_transform.json` 供测试归档。

## 11. 当前完成状态

以 `development_plan.md` 为准，当前 cloud 基础闭环已经具备：

- `ResourceResolver` / resource config。
- `AgentClient`，支持 Hermes、OpenClaw、mock。
- `ASR Client`，支持 mock、DashScope OpenAI Chat、Gradio/Qwen3。
- `TTS Client`，支持 mock、DashScope multimodal、HTTP JSON、Gradio、realtime WS 等资源。
- `SessionManager` / `DeviceSession`。
- 文本闭环：`handle_text -> Agent -> summary`。
- 音频闭环：`handle_audio -> ASR -> Agent -> TTS -> audio_url`。
- 设备隔离、取消、状态查询和 idle cleanup。
- `cloud/app` HTTP App Gateway 与 `/v1/device/audio` 设备响应映射。
- `reply_text_builder`、`agent_raw.txt`、`events.jsonl`、`reply_build_ms` 归档。
- `cloud/common` 公共 trace 归档模块，默认 `cloud/common/logs/`，本会话 app 测试默认 `cloud/tests/app_test/`。
- `hermes_session.jsonl` 只导入真实 Hermes export；mock 或缺失时写 `hermes_session_missing.json` / `agent_session_ref.json`。

待补齐：

- ESP32 端 `CustomCloudAIClient` 对接。
- 自动从 Hermes 服务按 `hermes_session_id` 主动导出 JSONL；当前先从已有 export 文件导入。

## 12. 后续扩展

v1 稳定后再扩展：

- WebSocket 状态推送。
- `run_audio_streaming` 对应的设备流式协议。
- Agent SSE / token 流。
- 逐句 TTS 与边生成边播放。
- 实时 ASR。
- 更完整的设备鉴权、多设备管理和云端主动推送。

这些扩展必须保持 Session 层只依赖语言级 Client 接口，不把供应商实现细节上泄到 Orchestrator 或设备协议。
