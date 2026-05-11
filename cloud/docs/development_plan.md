# 云端最小闭环分层开发计划

## 1. 目标

构建一套从底层到上层逐层验证的云端开发方案，服务模块之间保持独立、解耦。TTS、ASR、LLM、Hermes Agent 等模块不得互相依赖实现细节，只能通过稳定接口交互，例如 HTTP API、OpenAPI Schema、消息队列或事件协议。

本计划优先支持最小闭环验证：

```text
输入音频/文本
  -> ASR 或文本入口
  -> AgentClient 读取 config 选择 Hermes/OpenClaw/Mock
  -> hermes_request/openclaw_request 直连后端 Agent HTTP API
  -> TTS 语音合成
  -> 返回文本/音频结果
```

### 1.1 整体架构图

```text
┌─────────────────────────────────────────────────────────────────────┐
│                         Device / Client                             │
│              ESP32 / Web / CLI / Debug Console                      │
└───────────────────────────────┬─────────────────────────────────────┘
                                │ HTTP / WebSocket
                                ▼
┌─────────────────────────────────────────────────────────────────────┐
│                          App Gateway                                │
│        鉴权 / 请求校验 / trace_id / 设备连接管理                    │
└───────────────────────────────┬─────────────────────────────────────┘
                                │
                                ▼
┌─────────────────────────────────────────────────────────────────────┐
│                           Session                                   │
│                                                                     │
│  每个活跃设备一个 DeviceConversationWorker                          │
│  - 独立 device_id / conversation_id / trace_id                      │
│  - 负责该设备本轮对话全程                                           │
│  - 只依赖 AsrClient / AgentClient / TtsClient 接口                  │
│  - 通过资源注册表解析 service_url / resource_id                     │
│  - 不定义、不注入、不调用 LLM 接口                                  │
└───────────────────────────────┬─────────────────────────────────────┘
                                │
                                │ ResourceResolver
                                ▼
┌─────────────────────────────────────────────────────────────────────┐
│                         Config Registry                              │
│                                                                     │
│  cloud/configs/resources.json                                        │
│  resources.asr.default   -> asr resource url                         │
│  resources.agent.default -> agent service url                        │
│  resources.tts.default   -> tts resource url                         │
│                                                                     │
│  可通过配置切换 URL / resource_id，不改变 Orchestrator 业务逻辑       │
└───────────────┬──────────────────────┬──────────────────────┬──────┘
                │                      │                      │
                │ ASR Resource URL     │ Agent Resource URL   │ TTS Resource URL
                ▼                      ▼                      ▼
┌─────────────────────────┐  ┌───────────────────────────────┐  ┌─────────────────────────┐
│      ASR Resource        │  │ AgentClient + Requests         │  │      TTS Resource        │
│                         │  │                               │  │                         │
│  /v1/asr/transcribe     │  │  hermes_request               │  │  /v1/tts/synthesize     │
│  alibaba / whisper /    │  │  openclaw_request             │  │  alibaba / edge-tts /   │
│  mock / local           │  │  mock_request                 │  │  mock / local           │
└─────────────────────────┘  └───────────────┬───────────────┘  └─────────────────────────┘
                                             │
                                             │ user_id / device_id / conversation_id / model / metadata
                                             ▼
                                ┌─────────────────────────┐
                                │ Backend Agent Service   │
                                │                         │
                                │  Hermes / OpenClaw /    │
                                │  other agent / mock     │
                                │                         │
                                │  管理上下文/记忆/prompt │
                                │  调用 LLM Model API     │
                                └─────────────────────────┘
                                          │
                                          ▼
                             ┌─────────────────────────┐
                             │      LLM Model API      │
                             │  qwen-plus / qwen-max  │
                             │  其他兼容模型           │
                             │  仅后端 Agent 使用      │
                             └─────────────────────────┘
```

```text
生产环境：
  Orchestrator -> ResourceResolver -> service_url -> 独立资源服务

测试环境：
  Orchestrator -> ResourceResolver -> mock resource url

单机场景：
  Orchestrator -> ResourceResolver -> localhost resource url

关键约束：
  Orchestrator 永远不直接接触模型供应商、ASR 供应商、TTS 供应商的内部配置。
  ASR/TTS/Agent 的更换优先通过 service_url / resource_id 完成。
  LLM 模型通过 Agent 请求中的 model 参数透传给后端 Agent Service。
  会话上下文、用户喜好、习惯、长期/短期记忆、prompt 和工具策略由后端 Agent Service 管理。
  AgentClient 通过 hermes_request/openclaw_request/mock_request 直连后端 Agent 服务，不再启动项目侧 Agent 代理 server。
```

## 2. 核心原则

1. **接口优先**：先定义接口契约，再实现模块。
2. **模块独立**：模块之间不直接 import 对方代码，不共享内部数据结构。
3. **可替换实现**：阿里 API、Hermes Agent、本地 mock、未来其他供应商都应可替换。
4. **逐层开发**：底层基础设施先完成，上层编排后完成。
5. **每层可测**：每完成一个模块必须有单元测试、契约测试和最小 smoke test。
6. **失败隔离**：TTS、ASR、Agent 任一资源失败时，调用方只接收标准错误响应；资源背后的供应商错误由对应资源服务统一封装。
7. **配置外置**：API Key、模型名、资源 URL、超时、重试策略全部通过环境变量或配置文件注入。
8. **语言级接口隔离**：Orchestrator 业务逻辑只依赖 ASR/Agent/TTS 的接口抽象，不依赖具体资源实现；Orchestrator 不定义、不注入、不调用 LLM 接口，也不读取 ASR/TTS/LLM 供应商内部配置。
9. **每设备独立执行单元**：Orchestrator 为每个活跃设备创建轻量级协程或线程，负责该设备本轮对话全程，避免设备间状态互相污染。

## 3. 推荐目录结构

```text
cloud/
  contracts/
    openapi.yaml
    schemas/
      asr.schema.json
      tts.schema.json
      llm.schema.json
      agent.schema.json
  configs/
    resources.json
  clients/
    asr_client/
      __init__.py
      requests/
        alibaba_request.py
        mock_request.py
    tts_client/
      __init__.py
      requests/
        alibaba_request.py
        mock_request.py
    agent_client/
      __init__.py
      client.py
      resolver.py
      types.py
      requests/
        hermes_request.py
        openclaw_request.py
        mock_request.py
  shared/
    config/
    logging/
    errors/
    test-utils/
  tests/
    contract/
    integration/
    e2e/
  docs/
    architecture.md
    api.md
    deployment.md
```

`shared/` 只能放通用能力，例如配置读取、日志格式、错误码、测试工具。不得放具体业务模块逻辑。

## 4. 分层架构

```text
Layer 6: 应用入口层
  - HTTP API
  - WebSocket
  - 设备端接入
  - 管理后台

Layer 5: Session 会话管理层 (cloud/session/)
  - SessionManager：薄路由层，参数校验、ID 生成、设备分发、取消、状态查询
  - DeviceSession：per-device 执行单元，ASR → Agent → TTS 全流程均在锁内
  - 任务取消：检查点机制，支持外部通知终止，返回已完成步骤的部分结果
  - 进度状态：idle → transcribing → thinking → synthesizing → completed/cancelling
  - 自动取消：同设备新请求自动终止旧任务
  - 闲置回收：超过 TTL 的 DeviceSession 由 cleanup_idle() 清除
  - 只调用语言级接口 (AsrClient/AgentClient/TtsClient)，不 import 内部 adapter

Layer 4: 能力资源层
  - ResourceResolver：按 resource_id 解析 ASR/TTS/Agent service_url
  - ASR Resource：alibaba-asr / local-whisper / mock-asr
  - TTS Resource：alibaba-tts / edge-tts / mock-tts
  - AgentClient：通过 hermes_request / openclaw_request / mock_request 直连 Agent 服务
  - LLM 模型选择收敛在 Agent 请求参数或 resources.json 配置中

Layer 3: 接口契约层
  - OpenAPI
  - JSON Schema
  - 标准错误码
  - 标准 Request/Response

Layer 2: 基础设施层
  - 配置
  - 日志
  - 鉴权
  - 监控
  - 存储
  - 队列，可选

Layer 1: 测试与 Mock 层
  - Mock resource
  - Contract test
  - Unit test
  - Smoke test
```

## 5. 标准接口约定

### 5.1 通用响应格式

所有服务统一返回：

```json
{
  "ok": true,
  "data": {},
  "error": null,
  "trace_id": "string"
}
```

失败时：

```json
{
  "ok": false,
  "data": null,
  "error": {
    "code": "AGENT_LLM_TIMEOUT",
    "message": "Agent model request timed out",
    "retryable": true
  },
  "trace_id": "string"
}
```

### 5.2 ASR 服务接口

```http
POST /v1/asr/transcribe
Content-Type: multipart/form-data
```

请求：

```text
file: audio/wav 或 audio/mp3
language: zh-CN，可选
```

响应：

```json
{
  "text": "你好，请介绍今天的天气",
  "language": "zh-CN",
  "duration_ms": 3200
}
```

### 5.3 TTS 服务接口

```http
POST /v1/tts/synthesize
Content-Type: application/json
```

请求：

```json
{
  "text": "你好，我是你的桌面助手",
  "voice": "default",
  "format": "mp3"
}
```

响应：

```json
{
  "audio_url": "file-or-oss-url",
  "format": "mp3",
  "duration_ms": 1800
}
```

### 5.4 Config Resource 注册表

ASR/TTS/Agent 不通过 Orchestrator 内部代码分支切换，而是作为可配置资源 URL 暴露。Orchestrator 只通过 `ResourceResolver` 把 `resource_id` 解析为目标 URL；AgentClient 再根据 `backend` 选择 `hermes_request`、`openclaw_request` 或 `mock_request` 直连后端 Agent 服务。

资源注册表示例：

```json
{
  "resources": {
    "agent": {
      "default": "hermes-gemini-cliproxy",
      "items": {
        "hermes-qwen-bailian": {
          "url": "http://127.0.0.1:8643/v1/chat/completions",
          "timeout_ms": 120000,
          "backend": "hermes",
          "protocol": "http",
          "model": "qwen3.5-flash",
          "api_format": "openai_chat",
          "api_key_env": "API_SERVER_KEY",
          "hermes": {
            "profile": "qwen35-bailian",
            "port": 8643
          },
          "llm": {
            "model": "qwen3.5-flash",
            "provider": "alibaba-bailian",
            "description": "Descriptive only"
          }
        },
        "mock-agent": {
          "url": "mock://agent/run",
          "timeout_ms": 5000,
          "backend": "mock",
          "protocol": "http"
        }
      }
    }
  }
}
```

`backend` 和 `protocol` 字段只供 ResourceClient 层读取；Orchestrator 的 `ResourceResolver` 只解析 resource 配置，不理解也不依赖 Agent 的内部服务形态。

Orchestrator 调用规则：

```text
resource_id 未指定 -> 使用该能力 default resource
resource_id 已指定 -> 从 resources.<type>.items 中解析 service_url
解析失败 -> 返回 RESOURCE_NOT_FOUND
调用失败 -> 返回 RESOURCE_CALL_FAILED 或 RESOURCE_TIMEOUT
```

关键约束：

```text
Orchestrator 不关心 alibaba-asr、local-whisper、hermes、openclaw 的内部实现。
切换 ASR/TTS/Agent 优先修改 resources 配置，不修改 Orchestrator 业务逻辑。
Mock 和 Local 也作为资源 URL 注册，不作为 Orchestrator 内部分支。
```

### 5.5 Agent 请求中的模型选择与记忆所有权

LLM 不作为 Orchestrator 可直接调用的服务。Orchestrator 可以把 `model` 作为 Agent 请求参数透传给 AgentClient，但不理解模型 API 的内部细节。

用户喜好、习惯、长期记忆、短期上下文、prompt 构造、对话摘要都归 Hermes、OpenClaw 或其他后端 Agent Service 自行管理。Orchestrator 只传递连接和路由元数据，不存储、不解析、不总结文本语义上下文；AgentClient/request adapter 只做配置解析、请求转换、直连调用和错误归一。

Agent 请求示例：

```json
{
  "device_id": "esp32-001",
  "user_id": "default-user",
  "conversation_id": "conv-001",
  "task": "总结这段文本",
  "workspace": "/workspace/project",
  "mode": "session",
  "model": "qwen-plus",
  "timeout_ms": 120000,
  "metadata": {
    "input_type": "text",
    "locale": "zh-CN"
  }
}
```

后端 Agent Service 负责解释 `model`，例如映射到 DashScope、OpenRouter、本地兼容服务或其他实现。Orchestrator 只知道这是 Agent 的请求字段，不处理 LLM request/response；AgentClient/request adapter 只把该字段按目标 Agent API 格式传给选中的后端服务。

记忆边界：

```text
Orchestrator 保存：连接状态、设备活跃线程、trace_id、resource 调用状态。
AgentClient/request adapter 保存：无长期状态，只读取 config 并转换当前请求。
Hermes/OpenClaw/其他 Agent Service 保存：用户偏好、习惯、长期记忆、短期上下文、prompt、工具策略。
```

AgentClient 透传 `user_id`、`device_id`、`conversation_id`，但不读取、不写入、不总结文本语义内容。后端 Agent Service 自行决定：

```text
是否复用已有 Agent session
是否读取长期记忆
是否写入新的用户偏好
是否压缩或总结对话历史
```

### 5.6 AgentClient 直连架构

项目内不再启动 Agent 代理 server。AgentClient 读取 `cloud/configs/resources.json`，根据 `backend` 选择简单 request adapter，并直接请求 Hermes、OpenClaw 或 Mock Agent 服务。

```text
clients/agent_client/resolver.py
  -> 读取 url、timeout_ms、backend、protocol、model

clients/agent_client/client.py
  -> 构造项目级 Agent 请求
  -> 根据 endpoint.backend 分派到 request adapter

clients/agent_client/requests/hermes_request.py
  -> 将项目 AgentRun 请求转换为 Hermes HTTP API
  -> 直接 POST endpoint.url

clients/agent_client/requests/openclaw_request.py
  -> 将项目 AgentRun 请求转换为 OpenClaw HTTP API

clients/agent_client/requests/mock_request.py
  -> 固定响应，适合 unit/smoke test
```

关键约束：

```text
Orchestrator 只知道 AgentClient，不知道背后是 Hermes、OpenClaw 还是 Mock。
项目侧不启动 Agent 代理 server，不增加一次 HTTP 代理跳转。
AgentClient/request adapter 只做协议适配、错误映射和直连调用。
用户记忆和文本上下文不落在 Orchestrator，也不落在 AgentClient。
Hermes/OpenClaw/其他 Agent Service 自行管理上下文、记忆、prompt 和工具策略。
```

### 5.7 AgentClient 接口

上层不直接请求具体 Agent 服务，只调用 AgentClient。Hermes、OpenClaw、Mock Agent 都由 request adapter 按配置适配为统一项目结果。

语言级接口：

```text
AgentClient.run(task, workspace, options, resource_id, model) -> AgentRunResult
```

请求：

```json
{
  "device_id": "esp32-001",
  "user_id": "default-user",
  "conversation_id": "conv-001",
  "task": "检查项目 README 并总结运行方法",
  "workspace": "/workspace/project",
  "mode": "session",
  "model": "qwen-plus",
  "timeout_ms": 120000,
  "metadata": {
    "input_type": "text",
    "locale": "zh-CN"
  }
}
```

响应：

```json
{
  "ok": true,
  "data": {
    "status": "completed",
    "summary": "项目使用 ESP-IDF 构建，入口在 main/",
    "artifacts": [],
    "logs_ref": "session-id-or-log-url"
  },
  "error": null,
  "trace_id": "trace-001"
}
```

流式接口后续由 `AgentStreamClient` 按 `protocol: websocket` 直连后端 Agent Service；项目侧不新增 WebSocket 代理 server。

### 5.8 Orchestrator 内部语言级接口

Orchestrator 内部不得直接调用 ASR/Agent/TTS 的实现代码，只能依赖语言级接口。接口实现通过 ResourceResolver 解析资源 URL 后发起 HTTP 或 WebSocket 调用。Mock、Local、Hermes、OpenClaw、阿里 ASR/TTS 都是可配置资源，不作为 Orchestrator 内部分支。LLM 只作为 Agent 请求的 `model` 参数透传，Orchestrator 不定义 LLM client。

示例接口：

```text
AsrClient.transcribe(audio_ref, options, resource_id) -> TranscriptionResult
AgentClient.run(task, workspace, options, resource_id, model) -> AgentRunResult
TtsClient.synthesize(text, options, resource_id) -> TtsResult
```

资源客户端实现：

```text
AsrClient -> ResourceResolver(asr, resource_id) -> asr_client.requests.<backend> -> direct HTTP URL
AgentClient -> ResourceResolver(agent, resource_id) -> agent_client.requests.<backend> -> direct HTTP URL
TtsClient -> ResourceResolver(tts, resource_id) -> tts_client.requests.<backend> -> direct HTTP URL
```

Mock 和 Local 不再是 Orchestrator 内部特殊实现，而是资源注册表中的 URL：

```text
mock-asr -> http://mock-resources/v1/asr/transcribe
local-whisper -> http://localhost:18081/v1/asr/transcribe
mock-agent -> mock://agent/run
hermes -> http://localhost:28082/v1/agent/run
mock-tts -> http://mock-resources/v1/tts/synthesize
edge-tts -> http://localhost:18083/v1/tts/synthesize
```

禁止：

```text
Orchestrator import tts_client.requests 内部模块
Orchestrator import asr_client.requests 内部模块
Orchestrator import agent_client.requests 内部模块
Orchestrator import hermes_request/openclaw_request 内部模块
Orchestrator 业务逻辑直接调用 DashScope SDK
Orchestrator 业务逻辑直接拼接 Hermes CLI 命令
```

### 5.9 Session 会话管理层

Session 模块位于资源客户端与未来 HTTP 入口之间，负责设备会话的创建、路由、执行和取消。

**核心职责**：

- `SessionManager`：薄路由层，负责参数校验、ID 生成（`trace_id`、`session_id`）、按 `device_id` 获取或创建 `DeviceSession`，以及按设备取消和状态查询。不参与具体执行逻辑，不接触 ASR/TTS/Agent 的实现细节。
- `DeviceSession`：每设备独立的执行单元，拥有 per-device `threading.Lock` 保证同设备串行执行。掌握文本模式和音频模式的全流程，维护任务进度状态和取消信号。

**执行模式**：

- 文本模式：`handle_text` → DeviceSession → AgentClient → 文本回复。
- 音频模式：`handle_audio` → DeviceSession → ASR → Agent → TTS → 音频 URL。三步均在 per-device 锁内，保证一轮完整对话不可被同设备打断。ASR 识别文本后，若请求指定了 `task`，则以 `task` 替代 ASR 文本作为 Agent 输入。

**任务取消**：

- 外部可通过 `SessionManager.cancel_device(device_id)` 通知指定设备终止当前任务。
- DeviceSession 在每步 HTTP 调用前后设置检查点，检测到取消信号后：
  - 对文本模式返回 `status: "cancelled"` 及当前步骤的部分结果（Agent 回复，若已完成）。
  - 对音频模式返回 `status: "cancelled"` 及已完成步骤的部分结果（ASR 文本、Agent 回复）。
- 同设备收到新请求时，自动取消旧任务（`lock_timeout_seconds` 控制等待锁的超时）。

**任务状态**：

DeviceSession 通过 `status` 暴露当前执行阶段：`idle` → `transcribing` → `thinking` → `synthesizing` → `completed` / `cancelling`。外部可调用 `SessionManager.device_status(device_id)` 查询。

**会话 ID 映射**：

`session_id` 由调用方提供或自动生成（`uuid4`），经 AgentClient 透传至 `hermes_request`，与 `user_id`、`device_id` 组成 `sha256(user_id:device_id:session_id)` 作为 `X-Hermes-Session-Id` 传递给 Hermes Gateway，实现多轮对话上下文连续性。

**设备隔离**：

不同 `device_id` 映射到不同 `DeviceSession`，持有独立锁，可并行执行。闲置超过 `idle_ttl_seconds` 的 `DeviceSession` 由 `cleanup_idle()` 回收。

## 6. 开发阶段计划

### 阶段 0：环境基线

目标：确认最小开发环境可用。

任务：

1. 固定 Node.js、Python、包管理器版本。
2. 配置 `.env.example`。
3. 配置日志格式和 trace_id。
4. 创建测试命令。
5. 确认 DashScope API 可访问。

验收标准：

- `node --version` 正常。
- `python --version` 正常。
- DashScope smoke test 成功。
- 不打印任何 API Key。

测试：

```text
unit: 配置读取测试
smoke: 调用 DashScope 返回一句固定文本
```

### 阶段 1：接口契约层

目标：先定义所有模块的 API 契约。

任务：

1. 编写 `contracts/openapi.yaml`。
2. 编写 ASR/TTS/Agent JSON Schema，并在 Agent schema 中覆盖 model 参数和错误映射。
3. 定义标准错误码。
4. 定义 trace_id 传递规则。
5. 定义超时、重试、幂等字段。

验收标准：

- 所有接口都有 request/response schema。
- contract test 可以校验 mock 响应。
- 任何模块只依赖 contract，不依赖其他模块实现。

测试：

```text
unit: schema 校验测试
contract: mock request/response 必须符合 OpenAPI
```

### 阶段 2：基础设施层

目标：提供所有服务共享的非业务能力。

任务：

1. 配置模块：读取环境变量和默认配置。
2. 日志模块：结构化日志，包含 trace_id。
3. 错误模块：统一错误码和响应格式。
4. HTTP 客户端：统一 timeout、retry、proxy。
5. 存储接口：本地文件或 OSS 抽象接口。

验收标准：

- 业务模块不直接读取散落的环境变量。
- 所有错误都能转换为标准错误响应。
- 所有请求日志包含 trace_id。

测试：

```text
unit: config/logging/error/http-client/storage
smoke: 启动一个 dummy service 并返回标准响应
```

### 阶段 3：Capability Resource 注册与解析

目标：建立统一资源注册表和 `ResourceResolver`，让 ASR/TTS/Agent 都通过 URL 资源访问。

任务：

1. 定义 `cloud/configs/resources.json` 配置结构。
2. 实现 `ResourceResolver.resolve(type, resource_id)`。
3. 支持 default resource。
4. 支持 resource 级 timeout。
5. 实现资源不存在、URL 缺失、配置错误的标准错误。
6. 提供 mock resource URL 配置用于测试。

验收标准：

- Orchestrator 可通过 resource type 和 resource_id 解析 URL。
- 切换 ASR/TTS/Agent 只需要改资源配置。
- 不存在 Orchestrator 内部供应商类或供应商注入要求。
- LLM 不作为 Orchestrator resource，仅作为 Agent 请求中的 model 参数。

测试：

```text
unit: resource_id 解析、default fallback、错误配置、timeout 读取
contract: resources.json 示例通过 schema 校验
smoke: 解析 mock-agent/mock-asr/mock-tts 得到正确 URL
```

### 阶段 4：TTS Resource

目标：完成一个或多个独立 TTS Resource，它们都实现同一 HTTP 契约。

任务：

1. 实现 `POST /v1/tts/synthesize`。
2. 先实现 `mock-tts` 或 `alibaba-tts` resource。
3. 输出音频文件到本地存储或 OSS 抽象层。
4. 返回音频 URL 或文件引用。
5. 将 resource URL 写入资源注册表。

验收标准：

- 不依赖 ASR、Agent。
- Orchestrator 不知道该 URL 背后是阿里、Edge TTS、Mock 还是本地服务。
- 输入文本后能生成可播放音频或 mock 音频引用。
- 音频文件路径不暴露内部绝对路径，统一通过 storage ref 返回。

测试：

```text
unit: 文本校验、请求参数转换、storage 写入
contract: /v1/tts/synthesize 响应符合 schema
smoke: 调用 tts resource URL，输入 “你好”，返回 audio_url
```

### 阶段 5：ASR Resource

目标：完成一个或多个独立 ASR Resource，它们都实现同一 HTTP 契约。

任务：

1. 实现 `POST /v1/asr/transcribe`。
2. 先实现 `mock-asr` 或 `alibaba-asr` resource。
3. 支持 wav/mp3 基础格式。
4. 标准化识别文本、语言、时长。
5. 将 resource URL 写入资源注册表。

验收标准：

- 不依赖 TTS、Agent。
- Orchestrator 不知道该 URL 背后是阿里、Whisper、Mock 还是本地服务。
- 输入测试音频后返回文本。
- 音频上传大小和格式有边界校验。

测试：

```text
unit: 文件格式校验、请求参数转换、错误映射
contract: /v1/asr/transcribe 响应符合 schema
smoke: 调用 asr resource URL，使用固定测试音频，返回非空文本
```

### 阶段 6：AgentClient 直连 Agent

目标：将 Hermes、OpenClaw 或 Mock Agent 适配为 AgentClient 可直连的后端资源；上下文、记忆、prompt 和工具策略由后端 Agent Service 自行管理。

任务：

1. 新建 `cloud/configs/resources.json`，注册 `backend`、`protocol`、`url`、`timeout_ms`、默认模型。
2. 扩展 `ResourceResolver`，解析 `backend`、`protocol`、`model` 和额外 options。
3. 实现 `mock_request`，用于 unit test 和本地 smoke。
4. 实现 `hermes_request`，把项目协议转换为 Hermes 可接入的 HTTP API 格式。
5. 预留 `openclaw_request` 入口，但不在 Orchestrator 写 OpenClaw 分支。
6. Agent 请求支持 `user_id`、`device_id`、`conversation_id`、`model`、`metadata` 字段，模型解释、上下文策略和记忆读写由后端 Agent Service 自己负责。
7. 标准化任务状态：pending/running/completed/failed/timeout。
8. 保存 logs_ref，不把完整内部日志直接暴露给上层。

验收标准：

- 不依赖 TTS/ASR 的内部实现。
- 项目侧不启动 Agent 代理 server。
- Orchestrator 不知道该 URL 背后是 Hermes、OpenClaw 还是 Mock。
- AgentClient/request adapter 不使用 CLI 作为 Agent 运行路径。
- AgentClient/request adapter 不保存语义记忆，只负责根据配置连接后端 Agent、转换请求并返回统一结果。
- 后端 Agent Service 自行支持多轮对话、记忆和模型调用。
- 失败时返回标准错误。
- 不暴露 API Key、系统路径、敏感环境变量。

测试：

```text
unit: config 解析、backend 选择、请求转换、超时、响应解析、错误映射
integration: AgentClient -> ResourceResolver -> mock_request
integration: AgentClient -> ResourceResolver -> hermes_request -> fake Hermes HTTP server
smoke: AgentClient -> mock-agent，发送 hello / 你是我的个人助手--小叮当 / 你是谁
smoke: AgentClient -> hermes HTTP URL，发送同样三条 prompt，返回 completed 和非空 summary
```

### 阶段 7：编排层 Orchestrator

目标：组合 ASR、Agent、TTS，但不理解模块内部细节，也不直接接触 LLM。Orchestrator 为每个活跃设备创建一个轻量级协程或线程，作为该设备本轮对话的代理执行单元。

任务：

1. 实现 `POST /v1/conversation/text`。
2. 实现 `POST /v1/conversation/audio`。
3. 定义 `AsrClient`、`AgentClient`、`TtsClient` 语言级接口。
4. 实现 `ResourceResolver` 注入，用于解析 ASR/TTS/Agent resource URL。
5. 实现统一 resource client，用于按解析后的 URL 发起 HTTP 或 WebSocket 调用。
6. 通过配置选择 mock/local/remote resource，不在 Orchestrator 业务逻辑写分支。
7. 实现设备会话代理：每个 active device 拥有独立协程/线程、trace_id、conversation_id、timeout budget。
8. 支持流程开关：是否调用 Agent、是否生成 TTS。
9. 向 Agent 透传 `user_id/device_id/conversation_id/task/model/metadata`，但不保存或总结文本语义上下文。
10. 实现 trace_id 跨服务传递。
11. 实现超时、取消、局部失败和资源回收策略。

设备级执行模型：

```text
Device Request
  -> Orchestrator API
  -> DeviceConversationWorker(device_id, conversation_id)
  -> AsrClient / AgentClient / TtsClient interfaces
  -> ResourceResolver resolves resource URL
  -> resource client calls resolved HTTP/WS URL
  -> Standard response
```

验收标准：

- 编排层只知道语言级接口和资源 URL，不知道资源背后的实现。
- Orchestrator 业务逻辑中不得 import ASR/Agent/TTS 服务内部代码。
- Orchestrator 不包含 LLM client，不处理模型 API 响应。
- Orchestrator 不保存用户偏好、习惯、长期记忆、短期文本上下文或 prompt。
- 每个设备会话有独立执行上下文，设备间不共享可变对话状态。
- 单设备单轮对话完成后，协程/线程必须正常退出或回收到池中。
- 能完成文本闭环：user text -> Agent -> response。
- 能完成语音闭环：audio -> ASR -> Agent -> TTS。
- Agent 是文本理解、推理、工具调用的唯一入口。

测试：

```text
unit: 状态机、ResourceResolver 注入、设备上下文隔离、错误分支、超时分支
contract: resource client 调用 mock ASR/TTS/Agent HTTP/WS resource URL
integration: 真实 Agent resource + mock ASR/TTS resource
concurrency: 两个 device_id 同时请求时上下文不串线
smoke: 文本输入返回文本，音频输入返回音频引用
```

### 阶段 8：应用入口层

目标：面向设备端、前端或调试工具提供统一入口。

任务：

1. 定义设备端 API。
2. 支持 HTTP 请求。
3. 可选支持 WebSocket 流式状态。
4. 返回文本、音频 URL、状态码。
5. 提供最小调试页面或 CLI。

验收标准：

- ESP32 或调试客户端能调用云端接口。
- 入口层不直接调用 DashScope 或 Hermes。
- 入口层只调用 Orchestrator。

测试：

```text
unit: 参数校验、鉴权、响应格式
integration: 入口层 -> Orchestrator mock
e2e: 完整文本闭环
```

## 7. 模块解耦规则

### 允许

```text
orchestrator business logic -> AsrClient interface -> ResourceResolver -> ASR resource URL
orchestrator business logic -> AgentClient interface -> ResourceResolver -> Agent resource URL
orchestrator business logic -> TtsClient interface -> ResourceResolver -> TTS resource URL
mock/local/remote capability -> registered resource URL
agent request -> model field -> backend Agent Service resolves model internally
resource service -> 阿里 API / 本地能力 / Mock / 其他供应商
```

### 禁止

```text
asr_client import agent_client.requests
agent_client import tts_client.requests
agent_client 直接读取 orchestrator 内部状态
orchestrator 直接调用 DashScope SDK
orchestrator 直接调用 Hermes CLI
orchestrator import asr_client/agent_client/tts_client 内部 request adapter
orchestrator 业务逻辑依赖某个具体资源实现
orchestrator 定义或注入 LlmClient
orchestrator 读取 LLM_MODEL、DASHSCOPE_BASE_URL 等模型供应商配置
orchestrator 读取资源服务内部的供应商配置
orchestrator 为 mock/local/remote 写业务分支
业务模块直接读取其他模块数据库表
业务模块共享可变全局状态
```

## 8. 测试策略

每个模块完成后必须至少包含三类测试：

1. **Unit Test**：验证模块内部纯逻辑。
2. **Contract Test**：验证 HTTP request/response 符合 schema。
3. **Smoke Test**：启动模块并调用一次真实或 mock 接口。

推荐测试矩阵：

| 模块                          | Unit | Contract     | Smoke | 真实 API |
| --------------------------- | ---- | ------------ | ----- | ------ |
| config/logging/errors       | 必须   | 不需要          | 必须    | 不需要    |
| ResourceResolver            | 必须   | 配置 schema 必须 | 必须    | 不需要    |
| TTS Resource                | 必须   | 必须           | 必须    | 可选     |
| ASR Resource                | 必须   | 必须           | 必须    | 可选     |
| AgentClient/request adapter | 必须   | 必须           | 必须    | 必须     |
| Orchestrator                | 必须   | 必须           | 必须    | 分阶段    |
| App Gateway                 | 必须   | 必须           | 必须    | 最终 E2E |

## 9. 最小闭环里程碑

### M1：AgentClient 文本闭环

```text
AgentClient.run
  -> ResourceResolver
  -> hermes_request/mock_request
  -> model: qwen-plus
  -> 返回 completed summary
```

完成后冻结 AgentClient 对外接口，并将 Agent 更换收敛为 resources.json 配置。

### M2：Hermes Agent 工具闭环

```text
AgentClient.run
  -> hermes_request direct HTTP
  -> 可选工具调用
  -> 返回 completed summary
```

完成后冻结 Agent 任务接口。

### M3：文本编排闭环

```text
POST /v1/conversation/text
  -> AgentClient
  -> hermes_request/openclaw_request/mock_request
  -> model 参数
  -> 返回文本
```

完成后设备端可先接文本模式。

### M4：TTS 闭环

```text
POST /v1/tts/synthesize
  -> TTS Resource URL
  -> 返回 audio_url
```

完成后可把文本回复转语音。

### M5：ASR 闭环

```text
POST /v1/asr/transcribe
  -> ASR Resource URL
  -> 返回 text
```

完成后可接入麦克风输入。

### M6：完整语音闭环

```text
音频输入
  -> ASR Resource URL
  -> Orchestrator
  -> AgentClient
  -> model 参数
  -> TTS Resource URL
  -> 音频输出
```

## 10. 免费额度模型候选池

以下模型作为开发期优先候选，利用免费额度降低最小闭环和 smoke test 成本；上线或长期压测前必须重新确认额度、限流、价格和可用地域。

```text
TTS 候选：
  qwen3-tts-instruct-flash
  qwen3-tts-instruct-flash-2026-01-26
  qwen3-tts-instruct-flash-realtime
  qwen3-tts-instruct-flash-realtime-2026-01-22
  qwen3-tts-vd-2026-01-26
  qwen3-tts-vc-2026-01-22

ASR 候选：
  qwen3-asr-flash-2026-02-10
  qwen3-asr-flash-realtime-2026-02-10
  fun-asr-realtime-2026-02-28
  fun-asr-flash-8k-realtime
  fun-asr-flash-8k-realtime-2026-01-28

Agent/LLM 候选：
  qwen3.5-flash-2026-02-03
  qwen3.5-flash
  qwen3.6-flash
  qwen3.6-flash-2026-04-16
  qwen3.6-27b
  qwen3.6-max-preview
  qwen3.5-plus-2026-04-20
  deepseek-v4-flash
  deepseek-v4-pro
  kimi-k2.6
  glm-5.1
```

默认选择建议：

```text
开发期 Qwen Agent 试用：qwen3.5-flash
开发期 ASR 默认：qwen3-asr-flash-2026-02-10
开发期实时 ASR 默认：qwen3-asr-flash-realtime-2026-02-10
开发期 TTS 默认：qwen3-tts-instruct-flash
开发期实时 TTS 默认：qwen3-tts-instruct-flash-realtime
```

模型选择规则：

```text
Orchestrator 只透传 model 或 metadata，不理解模型能力。
Agent/ASR/TTS Resource Server 可读取默认模型配置。
最终模型调用、上下文、记忆和 prompt 策略仍归后端 Agent Service 或对应 ASR/TTS Resource 管理。
```

## 11. 配置建议

`.env.example`：

```env
DASHSCOPE_API_KEY=
DASHSCOPE_BASE_URL=https://dashscope.aliyuncs.com/compatible-mode/v1
RESOURCES_CONFIG=./cloud/configs/resources.json
DEFAULT_ASR_RESOURCE=qwen3-asr-flash-2026-02-10
DEFAULT_AGENT_RESOURCE=hermes-qwen-bailian
DEFAULT_TTS_RESOURCE=alibaba-tts
DEFAULT_AGENT_MODEL=qwen3.5-flash
DEFAULT_ASR_MODEL=qwen3-asr-flash-2026-02-10
DEFAULT_ASR_REALTIME_MODEL=qwen3-asr-flash-realtime-2026-02-10
DEFAULT_TTS_MODEL=qwen3-tts-instruct-flash
DEFAULT_TTS_REALTIME_MODEL=qwen3-tts-instruct-flash-realtime
STORAGE_PROVIDER=local
LOG_LEVEL=info
```

生产环境不得提交真实 `.env`。

客户端职责：

```text
项目侧不启动 Agent 代理 server。
Hermes/OpenClaw 作为外部 Agent Service 自行启动。
开发期 smoke 覆盖放在 cloud/tests，不保留运行期 smoke 脚本。
```

当前开发期默认验证：

```text
python3 -m unittest discover -s cloud/tests
```

## 12. 安全边界

1. API Key 只存在于环境变量或 secret manager。
2. 日志不得输出 API Key、Authorization header、完整用户隐私音频路径。
3. Hermes/OpenClaw workspace 必须限制在允许目录内。
4. Agent HTTP/WS backend 调用必须有 timeout 和连接关闭策略。
5. 对上传音频限制格式和大小。
6. 对所有外部 API 设置 timeout。
7. 对入口 API 加鉴权，最小闭环阶段可先使用本地 token。

## 13. 推荐开发顺序

```text
1. contracts/openapi.yaml
2. shared/interfaces
3. shared/config
4. shared/errors
5. shared/logging
6. configs/resources.json
7. clients/agent_client/resolver
8. clients/agent_client/requests/mock_request
9. clients/agent_client/requests/hermes_request
10. clients/agent_client/requests/openclaw_request
11. cloud/tests AgentClient smoke prompts
12. orchestrator text mode + per-device worker
13. clients/tts_client + request adapters
14. clients/asr_client + request adapters
15. orchestrator audio mode
16. app gateway / device API
17. e2e test
```

## 14. 每个模块完成定义

一个模块只有同时满足以下条件才算完成：

1. 接口已写入 OpenAPI。
2. 有语言级接口抽象。
3. 有 resource URL 注册项。
4. 有 mock resource 或 local resource。
5. 有 unit test。
6. 有 contract test。
7. 有 smoke test。
8. 错误响应符合统一格式。
9. README 或模块说明包含启动和测试命令。
10. 不依赖其他模块实现细节。

## 15. 当前完成状态与下一步

### 已完成

- ResourceResolver 完成，支持按 resource_type 和 resource_id 解析 URL、backend、timeout_ms、model。
- AgentClient 完成，支持 hermes_request（OpenAI Chat 兼容格式）、mock_request、openclaw_request 适配器。
- ASR Client 完成，支持 mock、DashScope openai_chat、Gradio、Qwen3 Gradio。
- TTS Client 完成，支持 mock、DashScope multimodal、HTTP JSON、Gradio。
- `resources.json` 中 ASR/Agent/TTS 资源均已注册（mock 和真实服务）。
- Session 会话管理层完成：
  - `SessionManager`：薄路由层，校验、ID 生成、设备分发、取消、状态查询。
  - `DeviceSession`：per-device 执行单元，全流程 ASR→Agent→TTS 均在锁内，支持取消和进度状态。
  - 文本闭环：`handle_text` → Agent → 文本回复。
  - 音频闭环：`handle_audio` → ASR → Agent → TTS → 音频 URL。
  - 通过 `X-Hermes-Session-Id = sha256(user_id:device_id:session_id)` 直连 Hermes Gateway 官方 API。
  - 多轮会话连续性和设备隔离已通过真实烟雾测试。

### 下一步

```text
Step 1: 实现 HTTP 入口层 (App Gateway)，将 SessionManager 封装为 POST /v1/conversation/text 和 /audio
Step 2: 接入 ESP32 设备端，实现端到端文本闭环
Step 3: 端到端语音闭环（ESP32 录音 → 云端 ASR → Agent → TTS → ESP32 播放）
```

## 16. 延迟优化方向（桌面摆件场景）

当前音频闭环实测 ~15s，桌面摆件对话需要目标 3-4s 感知延迟。瓶颈分析及优化方向：

### 16.1 当前瓶颈

| 步骤    | 耗时     | 占比  | 原因                                                                   |
| ----- | ------ | --- | -------------------------------------------------------------------- |
| ASR   | ~0.9s  | 6%  | DashScope qwen3-asr-flash HTTP 调用                                    |
| Agent | ~11.7s | 77% | Hermes Agent 全启动（system prompt + AGENTS.md + tools/skills + Qwen 推理） |
| TTS   | ~2.6s  | 17% | DashScope qwen3-tts HTTP 调用                                          |

### 16.2 优化方向

| 优先级 | 方向       | 预期收益          | 实现方式                                                                      |
| --- | -------- | ------------- | ------------------------------------------------------------------------- |
| P0  | 轻量模型调用   | Agent 降到 2-4s | 绕过 Hermes Agent 全启动流程，直接调 DashScope `/chat/completions` 用 `qwen3.5-flash` |
| P1  | 流式 TTS   | 感知延迟降 2s+     | Agent 每出半句即喂给 TTS 流式播放，不等完整文本                                             |
| P2  | 连接预热     | 首次降 1-2s      | HTTP keep-alive 复用，缓存常见问候回复                                               |
| P3  | 实时流式 ASR | 首字感知降 0.5s+   | `qwen3-asr-flash-realtime` WebSocket 流式识别，边说边出字                           |

### 16.3 架构兼容性

优化只涉及资源层下游替换，不改变 Session 层代码：

- `hermes_request` 的 `api_format: "openai_chat"` 可直接切换到纯模型调用
- `resources.json` 新增一个 `agent-direct` 资源指向 DashScope 直连即可
- ASR/TTS 流式能力在各自 request adapter 内实现，Session 层不感知
