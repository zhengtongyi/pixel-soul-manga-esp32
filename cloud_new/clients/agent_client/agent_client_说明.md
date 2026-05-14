# agent_client 工作说明

本文说明 [agent_client](.) 如何工作、一次 Agent 请求的逻辑顺序是什么，以及维护和接入时需要关注哪些行为。

## 1. 模块定位

`agent_client` 实现的是 `cloud_new` 客户端体系里的 Agent provider 调用层。

它的职责是：

1. 接收统一的 `AgentRequest`。
2. 校验用户文本、会话 metadata 和请求超时。
3. 把请求转换成 provider 需要的调用形式。
4. 调用 Hermes / OpenAI-compatible backend。
5. 把非流式响应转换成统一的 `AgentResult`。
6. 把流式 SSE 响应转换成统一的 `AgentStreamEvent`。
7. 输出 timing、diagnostics 和 provider 信息，便于调试和测试记录。

它不是 Agent runtime，也不管理 Hermes lifecycle、profile lifecycle、设备 WebSocket、PCM 下发、ASR、TTS 或句子切分。

当前主要 provider 是 [client_openai_chat.py](client_openai_chat.py)，用于调用 Hermes gateway 暴露的 OpenAI Chat Completions 接口。

## 2. 总体执行链路

建议按运行时顺序理解，而不是按源码顺序理解。整体可以分成三个阶段：配置与创建阶段、非流式请求阶段、流式请求阶段。

```text
配置与创建阶段（通常启动时发生一次）

agent_client.config.json / env / explicit path
        |
        v
config.py
  load_agent_client_config()
        |
        v
factory.py
  create_agent_client()
        |
        v
client_openai_chat.py / client_mock.py
  OpenAIChatAgentClient.__init__()
  MockAgentClient.__init__()
        |
        v
client ready
  - 校验 provider 配置
  - 不启动 Hermes
  - 不创建后台 worker
  - 不保存对话历史
```

```text
非流式 Agent 请求阶段（run）

caller
  await client.run(AgentRequest)
        |
        v
run()
  - validate_agent_request()
  - asyncio.to_thread(_run_sync)
        |
        v
_run_sync()
  - build OpenAI Chat payload
  - build headers
  - HTTP POST /v1/chat/completions
  - read response body
  - parse JSON
  - extract reply text
        |
        v
AgentResult
  - reply_text
  - status
  - artifacts
  - timing
  - provider_info.raw.diagnostics
```

```text
流式 Agent 请求阶段（stream）

caller
  async for event in client.stream(AgentRequest)
        |
        v
stream()
  - check provider streaming support
  - validate_agent_request()
  - create sync iterator
        |
        v
_stream_sync()
  - build OpenAI Chat payload with stream=true
  - build headers
  - HTTP POST /v1/chat/completions
  - read SSE data lines
  - extract delta text
        |
        v
AgentStreamEvent(delta)
  - event_type="delta"
  - delta=<partial text>
        |
        v
AgentStreamEvent(done)
  - event_type="done"
  - full_text=<accumulated text>
  - timing
  - provider_info.raw.diagnostics
```

核心路径是：配置解析 -> provider 选择 -> client 初始化 -> 请求校验 -> provider 调用 -> 结果映射。

## 3. 配置从哪里来

配置入口是 [config.py](config.py) 里的 `load_agent_client_config()`。

它会解析出通用 `AgentClientConfig`，字段包括：

- `provider`
- `url`
- `model`
- `api_key_env`
- `session_header`
- `max_text_chars`
- `timeout_s`
- `streaming`
- `hermes_profile`
- `hermes_port`

配置文件查找顺序是：

1. 调用方显式传入的配置路径。
2. 环境变量 `PIXEL_SOUL_AGENT_CONFIG`。
3. 当前目录下的 `agent_client.config.json`。
4. fallback 到 `agent_client.config.example.json`。

当前 [agent_client.config.example.json](agent_client.config.example.json) 默认 provider 是 `openai_chat`，并配置了本地 Hermes gateway 的 OpenAI-compatible endpoint。

## 4. factory 如何选择 provider

创建入口是 [factory.py](factory.py) 里的 `create_agent_client()`。

它会把这些 provider 名称映射到 `OpenAIChatAgentClient`：

- `openai_chat`
- `openai-chat`
- `hermes`
- `hermes_openai_chat`
- `hermes-openai-chat`

它会把这些 provider 名称映射到 `MockAgentClient`：

- `mock`
- `mock_agent`
- `mock-agent`

匹配后，factory 会把通用 `AgentClientConfig` 转成 provider 专用配置，再创建对应 client。

如果 provider 不在支持列表中，会抛出 `AGENT_UNSUPPORTED_PROVIDER`。

## 5. AgentClient 接口定义

公共协议定义在 [base.py](base.py)。

```python
class AgentClient(Protocol):
    async def run(self, request: AgentRequest) -> AgentResult:
        ...

    async def stream(self, request: AgentRequest) -> AsyncIterator[AgentStreamEvent]:
        ...

    async def close(self, *, drain: bool = True, timeout_s: float = 10.0) -> None:
        ...
```

接口含义：

- `run()`：一次完整 Agent 请求，返回完整文本。
- `stream()`：一次流式 Agent 请求，逐步返回 delta，最后返回 done。
- `close()`：统一生命周期入口；当前 HTTP provider 和 mock provider 都是 no-op。

注意：`AgentClient` 没有 `transcribe()` 或 `synthesize()`，因为 Agent 请求不是音频输入输出，而是文本和会话语义输入输出。

## 6. AgentRequest 和 metadata

核心类型定义在 [types.py](types.py)。

`AgentRequestMetadata` 字段：

- `device_id`
  - 设备标识。
  - 用于派生默认 `agent_session_key`。

- `session_id`
  - Cloud 侧当前活跃会话 ID。
  - 用于派生默认 `agent_session_key`。

- `turn_id`
  - 单轮请求 ID。
  - 当前只进入本地 diagnostics，不进入默认 OpenAI body。

- `agent_session_key`
  - 内部 Agent / Hermes 会话 key。
  - 优先作为 `X-Hermes-Session-Id`。
  - 如果未传入，provider fallback 会用 `sha256(device_id + ":" + session_id)` 派生。
  - 不下发给设备。

- `trace_id`
  - 链路追踪 ID。
  - 当前只进入本地 diagnostics，不进入默认 OpenAI body。

`AgentRequest` 字段：

- `user_text`
  - 用户文本输入。
  - 必须是非空字符串。

- `metadata`
  - 会话和追踪信息。

- `agent_hint`
  - 上游路由或策略层给 Agent 的提示。
  - 当前会拼接到 user message 后面。

- `mode`
  - 当前保留字段。
  - mock provider 会把它放入 raw diagnostics。

- `model`
  - 请求级模型覆盖。
  - 如果为空，使用 provider 配置里的默认 model。

- `timeout_s`
  - 请求级超时覆盖。
  - 如果为空，使用 provider 配置里的默认 timeout。
  - 小于等于 0 会被请求校验拒绝。

## 7. OpenAIChatAgentConfig 字段含义

`OpenAIChatAgentConfig` 是 Hermes / OpenAI-compatible provider 的专用配置。

字段说明：

- `base_url`
  - Chat Completions endpoint。
  - 当前默认是 `http://127.0.0.1:8645/v1/chat/completions`。
  - 必须是 http 或 https URL。

- `model`
  - OpenAI Chat payload 中的 `model` 字段。
  - 当前默认是 `deepseek-v4-flash`。

- `api_key_env`
  - API key 环境变量名。
  - 当前默认是 `API_SERVER_KEY`。
  - `_resolve_api_key()` 会先读环境变量，再读 `cloud_new/configs/agent.env`。
  - 不在配置 JSON 中保存 key 明文。

- `session_header`
  - Hermes session header 名称。
  - 当前默认是 `X-Hermes-Session-Id`。

- `max_text_chars`
  - `user_text` 最大长度。
  - 为 `None` 表示不限制。

- `timeout_s`
  - provider 默认 HTTP 超时时间。

- `streaming`
  - 是否允许调用 `stream()`。
  - 为 `False` 时，`stream()` 会抛出 `AGENT_UNSUPPORTED_FEATURE`。

- `hermes_profile`
  - 当前只是诊断字段。
  - 不参与 Hermes lifecycle 管理。

- `hermes_port`
  - 当前只是诊断字段。
  - 不参与端口监听或进程启动。

## 8. OpenAIChatAgentClient 初始化顺序

`OpenAIChatAgentClient.__init__()` 的执行顺序是：

1. 保存传入配置；没有传入时使用默认 `OpenAIChatAgentConfig()`。
2. 调用 `_validate_config()` 校验配置。
3. 初始化完成。

配置校验包括：

- `base_url` 必须非空。
- `base_url` 必须是 http 或 https。
- `model` 必须非空。
- `max_text_chars` 如果配置，必须大于 0。
- `timeout_s` 必须大于 0。
- `hermes_port` 如果配置，必须大于 0。

关键点：client 初始化时不会启动 Hermes gateway，也不会发起网络请求。

## 9. 非流式 run 的完整时序

`run()` 是上层非流式调用 Agent 的入口。

完整顺序是：

1. 调用 `validate_agent_request()` 校验请求。
2. 使用 `asyncio.to_thread()` 调用 `_run_sync()`。
3. `_run_sync()` 记录请求开始时间。
4. 调用 `_build_payload_and_headers(..., stream=False)`。
5. 把 payload 编码成 JSON bytes。
6. 使用 `urllib.request.Request` 构造 HTTP POST。
7. 调用 `urlopen()` 发起请求。
8. 记录响应头到达时间。
9. 读取完整响应体。
10. 解析 JSON。
11. 构造 diagnostics。
12. 调用 `_extract_result()` 提取回复文本、状态、artifacts 和 request id。
13. 调用 `validate_agent_result_text()` 拒绝空回复。
14. 组装 `AgentResult`。

这个设计让 `run()` 对外是 async 接口，但底层 `urllib` 同步 HTTP 请求不会直接阻塞 event loop。

## 10. 流式 stream 的完整时序

`stream()` 是上层流式调用 Agent 的入口。

完整顺序是：

1. 如果 `streaming=False`，抛出 `AGENT_UNSUPPORTED_FEATURE`。
2. 调用 `validate_agent_request()` 校验请求。
3. 创建 `_stream_sync()` 同步迭代器。
4. 每次通过 `asyncio.to_thread(_next_stream_event, iterator)` 从同步迭代器取一个事件。
5. `_stream_sync()` 构造 `stream=true` payload。
6. 发起 HTTP POST。
7. 按行读取 SSE 响应。
8. 忽略非 `data:` 行。
9. 遇到 `data: [DONE]` 停止读取。
10. 调用 `_extract_sse_delta(data)` 从 SSE JSON 中提取本次增量文本。
11. `_extract_sse_delta()` 当前按顺序兼容两种字段：
    - `choices[0].delta.content`：OpenAI Chat Completions streaming 标准格式。
    - `choices[0].text`：legacy 或部分 OpenAI-compatible backend 的兼容格式。
12. 每个有效 delta 立即产生一个 `AgentStreamEvent(event_type="delta")`，上层应优先消费 delta 做句子切分、TTS 调度或 UI 增量展示。
13. provider 内部同时累积 `full_text`，但它不是实时业务处理的等待点，只用于 done 事件的最终汇总、测试、记录、诊断和最终状态校准。
14. 流结束后，如果没有累积到任何有效文本，抛出 `AGENT_PROVIDER_EMPTY_RESPONSE`。
15. 产生最终 `AgentStreamEvent(event_type="done")`，携带 `full_text`、timing 和 diagnostics。

注意：当前流式实现负责把 SSE 变成文本 delta，不负责句子切分、TTS 调度或 PCM 下发。

## 11. 请求 payload 和 headers 如何构造

构造逻辑在 [client_openai_chat.py](client_openai_chat.py) 的 `_build_payload_and_headers()`。

Header：

```text
Content-Type: application/json
Authorization: Bearer <API key>              # 如果能解析到 key
X-Hermes-Session-Id: <agent_session_key>     # 默认 header 名称
```

API key 解析顺序：

1. 环境变量，例如 `API_SERVER_KEY`。
2. [cloud_new/configs/agent.env](../../configs/agent.env)。

`X-Hermes-Session-Id` 取值规则：

1. 优先使用 `request.metadata.agent_session_key`。
2. 如果未传入，使用 `sha256(device_id + ":" + session_id)`。

OpenAI Chat payload：

```json
{
  "model": "deepseek-v4-flash",
  "messages": [
    {
      "role": "user",
      "content": "<user_text + optional agent_hint>"
    }
  ],
  "stream": false
}
```

如果 `agent_hint` 非空，content 会变成：

```text
<user_text>

[Agent hint]
<agent_hint>
```

默认 payload 不包含：

- `user_id`
- `guest_user_id`
- `profile_id`
- `device_id`
- `session_id`
- `turn_id`
- `trace_id`

这些字段不进入默认 OpenAI body，避免把 Cloud 设备会话细节扩散到 provider body。

## 12. 响应如何映射成 AgentResult

`_extract_result()` 和 `_extract_summary()` 负责响应映射。

当前兼容的响应形态包括：

1. OpenAI Chat Completions：

```text
choices[0].message.content
```

2. OpenAI legacy text：

```text
choices[0].text
```

3. Hermes 或其他 wrapper 字段：

```text
summary
content
text
message
response
output
```

4. 如果响应是 `{"ok": false, "error": ...}`，会抛出 `AGENT_PROVIDER_BAD_RESPONSE`。

5. 如果无法提取出明确文本，会把响应 JSON 序列化为字符串作为 fallback。

最终 `AgentResult` 主要字段：

- `reply_text`
  - Agent 完整回复文本。

- `status`
  - provider 返回的 status。
  - 默认是 `completed`。

- `artifacts`
  - provider 返回的 artifacts。
  - 默认是空列表。

- `timing`
  - `started_at_ms`
  - `ended_at_ms`
  - `latency_ms`
  - `provider_latency_ms`

- `provider_info`
  - `provider = "openai_chat"`
  - `model`
  - `request_id`
  - `raw`

`provider_info.raw` 中包含：

- `diagnostics`
- `trace_id`
- `turn_id`

`diagnostics` 中包含：

- `agent_http_total_ms`
- `agent_http_ttfb_ms`
- `agent_http_read_ms`
- `agent_json_parse_ms`
- `agent_request_bytes`
- `agent_response_bytes`
- `agent_endpoint_host`
- `agent_endpoint_is_loopback`
- `agent_response_headers`
- `configured_hermes_profile`
- `configured_hermes_port`

这些字段适合调试、测试记录和性能观察，不建议业务逻辑强依赖 `raw` 的具体结构。

## 13. AgentStreamEvent 返回结构

流式返回事件统一使用 `AgentStreamEvent`。

流式 delta 提取由 [client_openai_chat.py](client_openai_chat.py) 的 `_extract_sse_delta()` 实现，当前优先读取 `choices[0].delta.content`，如果不存在则兼容读取 `choices[0].text`。

delta 事件：

```text
AgentStreamEvent(
  event_type="delta",
  delta=<partial text>,
  raw={...}
)
```

用于上层 sentence segmenter 或 UI 增量展示。

done 事件：

```text
AgentStreamEvent(
  event_type="done",
  full_text=<accumulated text>,
  timing=AgentTiming(...),
  provider_info=AgentProviderInfo(...)
)
```

用于标记本轮 Agent 输出结束，并提供完整文本和 diagnostics。

当前没有主动产生 `event_type="error"`；provider 错误会通过异常抛出。

## 14. MockAgentClient 的作用

[client_mock.py](client_mock.py) 是本地稳定测试 provider，不访问网络。

它的职责是：

1. 复用 `AgentRequest` 校验逻辑。
2. 返回确定性的 `AgentResult`。
3. 返回确定性的 delta 流。
4. 用于 unit test、pipeline mock 和后续 WebSocket E2E mock。

mock 回复规则：

```text
mock-agent: <user_text>
```

如果有 `agent_hint`：

```text
mock-agent: <user_text> (<agent_hint>)
```

mock streaming 行为：

- `streaming=True`：按 4 个字符切 chunk，逐个返回 delta，最后返回 done。
- `streaming=False`：调用 `stream()` 会抛出 `AGENT_UNSUPPORTED_FEATURE`。

## 15. 校验规则

校验逻辑在 [validation.py](validation.py)。

请求校验包括：

- `user_text` 必须是非空字符串。
- 如果配置 `max_text_chars`，`user_text` 不能超过限制。
- 如果请求级 `timeout_s` 非空，必须大于 0。
- `metadata.device_id` 必须非空。
- `metadata.session_id` 必须非空。
- `metadata.agent_session_key` 如果传入，必须非空。

结果校验包括：

- provider 返回文本必须是非空字符串。
- 空字符串或纯空白文本会抛出 `AGENT_PROVIDER_EMPTY_RESPONSE`。

## 16. 错误行为

### 配置错误

这些情况通常会抛出 `AGENT_INVALID_CONFIG`：

- 配置文件不存在。
- 配置文件不是合法 JSON。
- `providers` 不是对象。
- `default_provider` 未配置。
- provider 配置不是对象。
- `base_url` 为空或不是 http/https。
- `model` 为空。
- `max_text_chars <= 0`。
- `timeout_s <= 0`。
- `hermes_port <= 0`。

### provider 不支持

factory 收到未知 provider 时，会抛出 `AGENT_UNSUPPORTED_PROVIDER`。

### 输入错误

这些情况通常会被视为输入错误：

- `user_text` 为空。
- `user_text` 超过 `max_text_chars`。
- `device_id` 为空。
- `session_id` 为空。
- `agent_session_key` 是空字符串。
- 请求级 `timeout_s <= 0`。

### provider timeout

HTTP 请求超时时，会抛出 `AGENT_PROVIDER_TIMEOUT`。

### provider HTTP error

这些情况通常会抛出 `AGENT_PROVIDER_HTTP_ERROR`：

- HTTP 状态码错误。
- 网络连接失败。
- endpoint 不可达。

### provider bad response

这些情况通常会抛出 `AGENT_PROVIDER_BAD_RESPONSE`：

- 响应不是合法 JSON。
- 响应显式返回 `ok=false`。

### provider empty response

provider 返回空文本时，会抛出 `AGENT_PROVIDER_EMPTY_RESPONSE`。

### unsupported feature

provider 不支持 streaming，但调用方调用 `stream()` 时，会抛出 `AGENT_UNSUPPORTED_FEATURE`。

## 17. 与 ASR/TTS client 的相同点和差异

相同点：

1. 都使用统一的 typed request/result。
2. 都有 config loader。
3. 都由 factory 做 provider 选择。
4. 都把 provider 细节隔离到 `client_*.py`。
5. 都使用 typed error code。
6. 都输出 timing 和 provider_info。

差异点：

1. ASR 输入是音频，Agent 输入是文本和 session metadata。
2. TTS 输出是音频，Agent 输出是文本或文本 delta。
3. Qwen3 ASR 本地模型需要 queue/worker 串行推理；当前 Agent HTTP provider 不需要内部队列。
4. GPT-SoVITS TTS 可能依赖外部服务生命周期；当前 AgentClient 不管理 Hermes lifecycle。
5. AgentClient 有 `stream()`，用于后续 Agent SSE -> sentence_segmenter -> TTS 短句链路。
6. AgentClient 使用 `X-Hermes-Session-Id` 维护 Hermes 会话，不传 `user_id` / `profile_id`。

## 18. 业务边界

当前 `agent_client` 应保持这些边界：

```text
DeviceSession / voice_pipeline
        |
        v
AgentClient.run() / AgentClient.stream()
        |
        v
Hermes / OpenAI-compatible backend
```

`agent_client` 负责：

- provider 配置。
- 请求校验。
- HTTP/SSE 调用。
- 响应映射。
- timing 和 diagnostics。

`agent_client` 不负责：

- 设备 WebSocket。
- 唤醒词和设备状态机。
- ASR 音频转写。
- TTS 语音合成。
- sentence segmentation。
- PCM 下发。
- Hermes gateway 启动和停止。
- Hermes profile 管理。
- 长期记忆管理。
- project-side Agent Resource Server。

## 19. 测试场景描述

这里不按“覆盖率”描述，而按行为场景描述。

### 场景一：配置加载

目标：确认 example config 和环境变量覆盖可用。

应验证：

- example config 可加载。
- 默认 provider 是 `openai_chat`。
- `PIXEL_SOUL_AGENT_CONFIG` 可以覆盖配置路径。
- 缺失 default provider 会失败。

对应测试场景在 [test_agent_client_core.py](../../tests/agent_client/test_agent_client_core.py)。

### 场景二：factory 和配置边界

目标：确认 provider 选择和配置校验符合预期。

应验证：

- `mock` 创建 `MockAgentClient`。
- `openai_chat` / `hermes` 创建 `OpenAIChatAgentClient`。
- 未知 provider 会失败。
- 空 URL、空 model、非法 URL、非法 timeout、非法 queue-like 边界会失败。

对应测试场景是 `test_factory_creates_mock_and_openai_chat_clients` 和 `test_factory_rejects_invalid_boundaries`。

### 场景三：请求输入校验

目标：确认 Agent 请求必须提供合法文本和会话 metadata。

应验证：

- 空 `user_text` 会失败。
- 超过 `max_text_chars` 会失败。
- 缺 `device_id` 会失败。
- 缺 `session_id` 会失败。
- 空 `agent_session_key` 会失败。
- 请求级 `timeout_s <= 0` 会失败。

对应测试场景是 `test_request_validation_rejects_invalid_inputs`。

### 场景四：mock provider

目标：确认本地 mock 能稳定用于单测和后续 pipeline mock。

应验证：

- `run()` 返回确定性文本。
- `stream()` 返回 delta 和 done。
- `streaming=False` 时拒绝流式调用。

对应测试场景是 `test_mock_agent_run_and_stream` 和 `test_mock_agent_streaming_can_be_disabled`。

### 场景五：OpenAI Chat payload 和 header

目标：确认请求体和 header 符合 Hermes / OpenAI-compatible 调用约定。

应验证：

- payload 包含 `model`。
- payload 包含 `messages`。
- payload 包含 `stream=false` 或 `stream=true`。
- `agent_hint` 会拼接到 user message。
- `Authorization` 使用 API key。
- `X-Hermes-Session-Id` 使用 `agent_session_key`。
- payload 不包含 `user_id` / `guest_user_id` / `profile_id` / `device_id` / `session_id`。

对应测试场景是 `test_openai_chat_sends_expected_payload_and_headers`。

### 场景六：API key fallback

目标：确认 AgentClient 不读取旧 `cloud` 配置目录。

应验证：

- 环境变量为空时，可以从 `cloud_new/configs/agent.env` 读取 API key。
- fallback 路径由 `AGENT_ENV_PATH` 指向 `cloud_new` 侧。

对应测试场景是 `test_openai_chat_reads_api_key_from_cloud_new_agent_env_only`。

### 场景七：agent_session_key fallback

目标：确认上层未传 `agent_session_key` 时，provider 能按当前身份模型派生 Hermes session。

应验证：

- fallback 值是 `sha256(device_id + ":" + session_id)`。
- 不使用 `user_id` 参与 hash。

对应测试场景是 `test_openai_chat_derives_session_key_without_user_id`。

### 场景八：空响应拒绝

目标：确认 provider 返回空文本时不会被当成成功结果。

应验证：

- `choices[0].message.content == ""` 会触发 `AGENT_PROVIDER_EMPTY_RESPONSE`。

对应测试场景是 `test_openai_chat_rejects_empty_response_text`。

### 场景九：SSE streaming

目标：确认 OpenAI-compatible SSE 可以映射成统一流式事件。

应验证：

- 多个 `_extract_sse_delta()` 提取出的有效 delta 会变成多个 delta event。
- `_extract_sse_delta()` 优先读取 `choices[0].delta.content`，并兼容 `choices[0].text`。
- 收到 `[DONE]` 后产生 done event。
- done event 的 `full_text` 是所有 delta 拼接结果。
- 请求 payload 中 `stream=true`。

对应测试场景是 `test_openai_chat_streaming_events`。

### 场景十：真实 Hermes smoke

目标：确认在真实 Hermes gateway、真实 DeepSeek profile 和真实 API key 下，完整调用链路可以跑通。

前置条件：

- Hermes gateway 已外部启动。
- `127.0.0.1:8645/v1/chat/completions` 可访问。
- `API_SERVER_KEY` 可从环境变量或 `cloud_new/configs/agent.env` 读取。
- real smoke 使用环境变量 gated，避免普通单测依赖真实服务。

应验证：

- HTTP 请求成功。
- `reply_text` 非空。
- `provider` 是 `openai_chat`。
- `model` 是目标模型。
- timing 和 diagnostics 存在。

## 20. 常见误解

1. `agent_client` 不会启动 Hermes gateway。
2. `hermes_profile` / `hermes_port` 当前只是 diagnostics，不代表 lifecycle 管理。
3. `AgentClient.run()` 是 async，但底层 `urllib` HTTP 调用通过 `asyncio.to_thread()` 执行。
4. `AgentClient.stream()` 只负责 SSE -> delta，不负责切句和 TTS。
5. 默认 OpenAI payload 不包含 `device_id` / `session_id` / `turn_id` / `trace_id`。
6. `agent_session_key` 不下发给设备，只用于 Hermes session header。
7. 未传 `agent_session_key` 时，fallback hash 使用 `device_id:session_id`，不使用 `user_id`。
8. mock provider 不访问网络，不能代表真实 Hermes 可用。
9. core 测试通过只说明 client 逻辑可用，不代表真实 Hermes gateway 已启动。
10. `provider_info.raw` 是调试和观测信息，不建议作为稳定业务接口依赖。

## 21. 建议维护关注点

后续维护这个 client 时，优先关注这些边界：

1. `agent_session_key` 是否由 Session 层统一生成并传入。
2. 是否仍需要 provider 内 fallback hash；如果 Session 层稳定生成，可减少 fallback 依赖。
3. Hermes backend 是否只需要 `X-Hermes-Session-Id`，还是还需要 trace header。
4. 是否需要把 `trace_id` / `turn_id` 显式放入 header，而不是 body。
5. `agent_hint` 拼接格式是否与 Hermes prompt 约定一致。
6. SSE malformed data 的处理策略是否需要从“跳过”改成 typed error。
7. 是否需要支持 tool call / function call 事件。
8. 是否需要在 `AgentStreamEvent` 中区分 role、reasoning、content、tool_call 等更细粒度事件。
9. `max_text_chars` 是否要与上游 sentence/router 策略统一。
10. 真实 Hermes smoke 不要断言固定文本，因为大模型输出可能不稳定。
11. 如果后续增加其他 OpenAI-compatible backend，应继续避免把设备身份明文塞进默认 payload。
12. 如果后续引入 provider 并发限制，应单独设计 queue/worker，不要直接复制 ASR/TTS 的本地模型队列逻辑。
