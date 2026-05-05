# Session 会话管理层架构

## 1. 整体位置

```text
┌──────────────┐     ┌──────────────┐     ┌──────────────┐
│  AsrClient   │     │ AgentClient  │     │  TtsClient   │
│ (语音识别)   │     │ (对话推理)   │     │ (语音合成)   │
└──────┬───────┘     └──────┬───────┘     └──────┬───────┘
       │                    │                    │
       └────────────────────┼────────────────────┘
                            │
                   ┌────────┴────────┐
                   │  SessionManager │  ← 路由分发 + ID生成 + 取消
                   │  DeviceSession  │  ← 全流程执行 + 状态 + 锁
                   └────────┬────────┘
                            │
                    ┌───────┴───────┐
                    │  外部调用方    │
                    │ ESP32 / HTTP  │
                    └───────────────┘
```

## 2. 两个核心类的职责

### 2.1 SessionManager（会话管理器）

| 职责 | 说明 |
|---|---|
| 持有客户端引用 | `agent_client`, `asr_client`, `tts_client` |
| 参数校验入口 | 校验 `task/workspace/user_id/device_id/audio_ref` 非空 |
| ID 生成 | `trace_id`（每请求唯一）, `session_id`（调用方传来或自动生成） |
| 设备分发 | 按 `device_id` 获取或创建 DeviceSession |
| 取消与状态 | `cancel_device()` 通知终止, `device_status()` 查询进度 |
| 闲置回收 | `cleanup_idle()` 删除超过 TTL 的空闲设备 |

SessionManager 不参与具体执行，不接触 ASR/TTS/Agent 的实现细节。

### 2.2 DeviceSession（设备会话）

每个物理设备对应一个 DeviceSession 实例，是该设备所有对话的执行单元。

| 职责 | 说明 |
|---|---|
| 全流程执行 | 文本模式：Agent 一步；音频模式：ASR → Agent → TTS 三步 |
| 设备隔离 | per-device `threading.Lock`，同设备串行，不同设备并行 |
| 进度状态 | `idle → transcribing → thinking → synthesizing → completed/cancelling` |
| 取消机制 | 三步间各设检查点，收到取消信号后终止并返回已完成步骤的部分数据 |
| 活动时间 | 记录 `last_active_at`，供 SessionManager 判断闲置 |

## 3. 文本模式流程

```text
调用方
  │  SessionTextRequest { task, workspace, user_id, device_id, session_id?, model, metadata, timeout_ms }
  ▼
SessionManager.handle_text(request)
  │
  ├─ trace_id = uuid4()                        ← 每请求唯一
  ├─ 校验：task, workspace, user_id, device_id 非空
  │   └─ 失败 → error_envelope "INVALID_REQUEST"
  │
  ├─ session_id = request.session_id or uuid4()
  ├─ cancel_device(device_id)                   ← 自动取消同设备旧任务
  ├─ 获取或创建 DeviceSession(device_id)
  │
  ▼
DeviceSession.run_text(request, session_id, trace_id)
  │
  ├─ acquire per-device Lock
  │   └─ 超时 → error_envelope "DEVICE_BUSY"
  │
  ├─ clear cancel flag (新任务开始)
  ├─ 检查取消信号 (检查点0)
  │   └─ 已取消 → status="cancelled", summary=""
  │
  ├─ status = "thinking"
  ├─ agent_client.run(task, workspace, mode="session", ...)
  │   │
  │   ├─ ResourceResolver → 解析 agent 资源 URL
  │   ├─ hermes_request:
  │   │   POST http://127.0.0.1:8642/v1/chat/completions
  │   │   Authorization: Bearer <API_SERVER_KEY>
  │   │   X-Hermes-Session-Id: sha256(user_id:device_id:session_id)
  │   │   Body: { model, messages: [{role:"user", content:task}], stream:false }
  │   └─ Hermes Gateway → DashScope Qwen → 返回
  │
  ├─ 检查取消信号 (检查点1)
  │   └─ 已取消 → status="cancelled", 返回已完成步骤: summary
  │
  └─ status = "completed"
     → SessionTextData { session_id, status:"completed", summary, artifacts, logs_ref }
     → success_envelope
```

## 4. 音频模式流程

```text
调用方
  │  SessionAudioRequest { audio_ref, task?, workspace, user_id, device_id, session_id?, model, metadata, timeout_ms }
  ▼
SessionManager.handle_audio(request)
  │
  ├─ trace_id = uuid4()
  ├─ 校验：audio_ref, workspace, user_id, device_id 非空
  │   └─ 失败 → error_envelope "INVALID_REQUEST"
  │
  ├─ session_id = request.session_id or uuid4()
  ├─ cancel_device(device_id)
  ├─ 获取或创建 DeviceSession(device_id)
  │
  ▼
DeviceSession.run_audio(request, session_id, trace_id)
  │
  ├─ asr_client 或 tts_client 为 None?
  │   └─ → error_envelope "MISSING_RESOURCE"
  │
  ├─ acquire per-device Lock
  │   └─ 超时 → error_envelope "DEVICE_BUSY"
  │
  ├─ clear cancel flag
  ├─ 检查取消信号 (检查点0)
  │   └─ 已取消 → status="cancelled", 空数据
  │
  ├─ [Step 1] status = "transcribing"
  │   ├─ asr_client.transcribe(audio_ref, ...)
  │   │   │
  │   │   └─ openai_chat_request:
  │   │       读取音频文件 → base64 编码
  │   │       POST DashScope /chat/completions
  │   │       model: qwen3-asr-flash
  │   │       content: [{type:"input_audio", input_audio:{data:...}}]
  │   │
  │   ├─ 异常 → error_envelope "ASR_FAILED"
  │   ├─ 空文本 → error_envelope "ASR_FAILED"
  │   ├─ 检查取消信号 (检查点1)
  │   │   └─ 已取消 → status="cancelled", 返回 asr_text + asr_details
  │   └─ asr_text 就绪
  │
  ├─ [Step 2] status = "thinking"
  │   ├─ task = request.task or asr_text    ← 显式task覆盖ASR文本
  │   ├─ agent_client.run(task, ...)
  │   │   └─ hermes_request → Hermes Gateway → Qwen
  │   ├─ 异常 → error_envelope "AGENT_RUN_FAILED"
  │   ├─ 检查取消信号 (检查点2)
  │   │   └─ 已取消 → status="cancelled", 返回 asr_text + agent_summary
  │   └─ agent_summary 就绪
  │
  ├─ [Step 3] status = "synthesizing"
  │   ├─ tts_client.synthesize(agent_summary, ...)
  │   │   │
  │   │   └─ dashscope_multimodal_request:
  │   │       POST DashScope /multimodal-generation/generation
  │   │       model: qwen3-tts-instruct-flash
  │   │       input: { text: agent_summary, voice: "Cherry" }
  │   │       output.audio.url → OSS WAV 文件地址
  │   │
  │   ├─ 异常 → error_envelope "TTS_FAILED"
  │   └─ tts_audio_url 就绪
  │
  └─ status = "completed"
     → SessionAudioData {
         session_id, status:"completed",
         asr_text, agent_summary,
         tts_audio_url, tts_format,
         asr_details: { language, duration_ms }
       }
     → success_envelope
```

## 5. 取消机制

### 5.1 触发方式

- **外部主动取消**：调用 `SessionManager.cancel_device(device_id)` → DeviceSession.cancel() → 设置 `_cancel` Event + status="cancelling"
- **同设备新请求**：`handle_text` / `handle_audio` 在委托前自动调用 `cancel_device(device_id)`
- **闲置回收**：`cleanup_idle()` 删除过期 DeviceSession，但不主动取消正在执行的任务

### 5.2 检查点位置

```text
run_text:
  获取锁后 → 检查     (检查点0: 还没调Agent)
  Agent返回后 → 检查  (检查点1: Agent已完成)

run_audio:
  获取锁后 → 检查     (检查点0: 还没调ASR)
  ASR返回后 → 检查    (检查点1: ASR已完成)
  Agent返回后 → 检查  (检查点2: ASR+Agent已完成)
```

HTTP 调用过程中（`urllib.urlopen` 阻塞期间）不响应取消，仅在调用间隙检查。

### 5.3 取消时的返回值

| 取消时机 | 文本模式返回 | 音频模式返回 |
|---|---|---|
| 任何步骤前 | status:"cancelled", summary:"" | status:"cancelled", asr_text:"", agent_summary:"", audio_url:"" |
| ASR 完成后 | — | status:"cancelled", asr_text + asr_details |
| Agent 完成后 | status:"cancelled", summary | status:"cancelled", asr_text + agent_summary |

取消始终返回 `ok: true`，通过 `data.status == "cancelled"` 标识，已完成的步骤数据一并返回。

## 6. 设备隔离与并发

```text
SessionManager._device_sessions = {
  "esp32-001" → DeviceSession { _lock_A, status }
  "esp32-002" → DeviceSession { _lock_B, status }
}

同一 device_id → 同一 DeviceSession → 同一把 Lock
  → 同设备两轮请求串行执行，不会并发窜线
  → 新请求自动取消旧任务（旧任务在下次检查点终止并释放锁）

不同 device_id → 不同 DeviceSession → 不同 Lock
  → 可真正并行执行，互不干扰
```

`lock_timeout_seconds` 控制等待锁的最长时间。默认 0 表示不等待，立即返回 DEVICE_BUSY。

## 7. 会话连续性与 ID 映射

```text
调用方提供 session_id 或 SessionManager 自动生成 (uuid4)
        │
        ├─ 进入 DeviceSession → 透传至 AgentClient
        │
        └─ hermes_request (openai_chat adapter):
             X-Hermes-Session-Id = sha256(user_id + ":" + device_id + ":" + session_id)
                                   │
                                   └─ Hermes Gateway 用此 ID 持久化会话历史
                                      后续请求同一 ID → 自动加载历史 → 多轮对话连续
```

关键点：
- `session_id` 是项目自己的概念，Hermes 不感知
- `X-Hermes-Session-Id` 是由三字段派生的稳定 hash，保证不同 user/device 的 session 不碰撞
- 调用方只需保持 `session_id` 不变，多轮上下文即自动延续

## 8. 错误码全集

| 错误码 | 触发条件 | 来源步骤 |
|---|---|---|
| `INVALID_REQUEST` | 必填字段为空 | 入口校验 |
| `MISSING_RESOURCE` | asr_client 或 tts_client 未注入 | 音频入口 |
| `DEVICE_BUSY` | 设备锁被占用且超时 | 锁获取 |
| `ASR_FAILED` | ASR HTTP 调用异常或返回空文本 | Step 1 |
| `AGENT_TIMEOUT` | Agent HTTP 请求超时 | Step 2 |
| `AGENT_RUN_FAILED` | Agent HTTP 请求其他异常 | Step 2 |
| `TTS_FAILED` | TTS HTTP 调用异常 | Step 3 |

## 9. 状态机

```text
    ┌──────┐
    │ idle │ ←──────────────────────── 启动 / 任务完成
    └──┬───┘
       │ run_audio() / run_text()
       ▼
    ┌──────────────┐
    │ transcribing │ (仅音频模式)
    └──────┬───────┘
           │ ASR完成
           ▼
    ┌───────────┐
    │ thinking  │
    └─────┬─────┘
          │ Agent完成
          ▼
    ┌──────────────┐
    │ synthesizing │ (仅音频模式)
    └──────┬───────┘
           │ TTS完成              cancel() 被调用
           ▼                      ▼
    ┌───────────┐           ┌────────────┐
    │ completed │           │ cancelling │ ←── 可在除 idle 外任意状态切入
    └───────────┘           └──────┬─────┘
                                   │ 下一检查点到达
                                   ▼
                            ┌───────────┐
                            │ idle      │ (取消完成)
                            └───────────┘
```

## 10. 调用示例

### 文本模式

```text
manager = SessionManager(agent_client)
request = SessionTextRequest(
    task="今天天气怎么样？",
    workspace="/workspace",
    user_id="user-1",
    device_id="esp32-001",
    session_id="conv-001",   ← 多轮保持同一个
    model="qwen3.6-flash",
)
response = manager.handle_text(request)
# → { ok: true, data: { session_id:"conv-001", status:"completed", summary:"..." } }
```

### 音频模式

```text
manager = SessionManager(agent_client, asr_client=asr, tts_client=tts)
request = SessionAudioRequest(
    audio_ref="/tmp/recording.wav",
    workspace="/workspace",
    user_id="user-1",
    device_id="esp32-001",
    session_id="conv-002",
)
response = manager.handle_audio(request)
# → { ok: true, data: { session_id:"conv-002", status:"completed",
#     asr_text:"今天天气怎么样", agent_summary:"今天晴...", tts_audio_url:"http://..." } }
```

### 取消任务

```text
# 外部某线程
manager.cancel_device("esp32-001")

# 查询状态
status = manager.device_status("esp32-001")
# → "cancelling" 或 "idle"
```

## 11. 测试覆盖

- 文本模式：参数透传、session_id 生成与保留、校验、异常、同设备取消、不同设备隔离、闲置清理、设备状态查询
- 音频模式：全链路成功、ASR 失败短路、ASR 空文本、TTS 失败、资源缺失、显式 task 覆盖、取消终止并返回部分结果、进度状态变化
- 共 70 个 unittest (所有已有测试不回归)
- 真实烟雾测试：mock+mock+mock、mock+real+mock、real+real+real 三层均通过
