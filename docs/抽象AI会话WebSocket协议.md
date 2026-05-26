# 抽象 AI 会话 WebSocket 协议

本文定义一个抽象的 Client / Server AI 会话 WebSocket 协议。协议只描述双方可观察的消息、字段、回复和数据流，不定义 Client 的 UI 状态机，也不定义 Server 的内部状态机。

核心模型：**WebSocket 连接建立后，Client 发送 `session_start`，Server 返回 `session_start_ack` 后即开启一个 AI session；session active 后 Client 在本地唤醒发生时发送 `wake_start` 通知 Server 做冷启动或预热；`wake_start` 成功发送后 Client 才能持续上传音频 binary frame；Server 识别到有效人声后发送 `turn_new` 开启新 turn，并下发文本与二进制音频输出；`turn_done` 表示当前 turn 正常完成；任一方可发送 `session_close` 收口 session 并关闭 WebSocket。**

## 1. 总体业务泳道图

### 1.1 正常连接、持续上行、多轮输出

```text
Client                                      Server
  |                                           |
  |--- WebSocket connect -------------------->|
  |                                           |
  |--- session_start ------------------------>|
  |    client_id                              |
  |    input/output media config              |
  |                                           |
  |<-- session_start_ack ---------------------|
  |    session_id                             |
  |    confirmed fixed media config           |
  |                                           |
  |================ session active ===========|
  |                                           |
  |--- wake_start --------------------------->|  local wake detected; optional warmup
  |                                           |
  |--- binary input audio ------------------->|  continuous upstream audio
  |--- binary input audio ------------------->|
  |--- binary input audio ------------------->|
  |                                           |
  |<-- turn_new ------------------------------|  valid voice detected
  |    turn_id=turn_001                       |
  |                                           |
  |<-- output_text ---------------------------|  turn_001
  |<-- binary output audio -------------------|
  |<-- binary output audio -------------------|
  |<-- turn_done -----------------------------|
  |                                           |
  |--- binary input audio ------------------->|  same session, next user speech
  |--- binary input audio ------------------->|
  |                                           |
  |<-- turn_new ------------------------------|  turn_002
  |<-- output_text ---------------------------|
  |<-- binary output audio -------------------|
  |<-- turn_done -----------------------------|
  |                                           |
```

### 1.2 `turn_done` 前插入新 turn

```text
Client                                      Server
  |                                           |
  |<-- turn_new(turn_001) --------------------|
  |<-- output_text(turn_001) -----------------|
  |<-- binary output audio -------------------|
  |                                           |
  |--- binary input audio ------------------->|  user speaks while output is active
  |--- binary input audio ------------------->|
  |                                           |
  |<-- turn_new(turn_002) --------------------|  valid voice detected
  |                                           |
  |        turn_001 is implicitly replaced     |
  |        late turn_001 output is discarded   |
  |                                           |
  |<-- output_text(turn_002) -----------------|
  |<-- binary output audio -------------------|
  |<-- turn_done(turn_002) -------------------|
  |                                           |
```

说明：`turn_new` 是强边界。Server 在任意阶段识别到新的有效人声后，都可以发送新的 `turn_new`。如果旧 turn 尚未 `turn_done`，旧 turn 被新 turn 隐式取代；是否取消旧任务、停止旧输出、释放旧资源，由 Client 和 Server 各自内部决策，协议层不再额外发送显式取消消息。

风险提醒：该策略依赖 Server 能准确判断“有效人声”。如果环境噪声、输出回放声或误触发音频被识别为有效人声，当前回复会被错误中断；协议实现需要结合人声检测、回声抑制或置信度门限降低误中断风险。

### 1.3 Server session 超时关闭

```text
Client                                      Server
  |                                           |
  |================ session active ===========|
  |                                           |
  |        no input audio for 45s              |
  |        OR no valid voice for 45s           |
  |                                           |
  |<-- session_close -------------------------|
  |    reason=input_audio_idle_timeout         |
  |    OR reason=no_voice_timeout              |
  |                                           |
  |<-- WebSocket close ------------------------|
  |                                           |
```

### 1.4 Client session 超时关闭

```text
Client                                      Server
  |                                           |
  |================ session active ===========|
  |                                           |
  |        no Server message for 60s           |
  |                                           |
  |--- session_close ------------------------>|
  |    reason=server_message_timeout           |
  |                                           |
  |--- WebSocket close ----------------------->|
  |                                           |
```

### 1.5 Client 主动关闭 session

```text
Client                                      Server
  |                                           |
  |--- session_close ------------------------>|
  |    reason=client_request                  |
  |                                           |
  |--- WebSocket close ----------------------->|
  |                                           |
```

### 1.6 协议错误断开

```text
Client                                      Server
  |                                           |
  |--- invalid message ---------------------->|
  |                                           |
  |<-- error ---------------------------------|
  |    code=unsupported_message_type          |
  |    scope=connection                       |
  |                                           |
  |<-- session_close -------------------------|
  |    reason=protocol_error                  |
  |                                           |
  |<-- WebSocket close ------------------------|
  |                                           |
```

## 2. 目标与非目标

### 2.1 目标

- 定义 Client / Server 的 WebSocket 消息集合。
- 定义 WebSocket connection 与 AI session 的业务模型和管理规则。
- 定义 `session_start` 即开启 session 的协议动作。
- 定义 `wake_start` 表达 Client 本地唤醒后的 Server 冷启动或预热通知。
- 定义 session active 期间持续音频上传，以及 Server 下发文本和二进制音频的规则。
- 定义 Server 如何用 `turn_new` 表达新 turn 开始，用 `turn_done` 表达 turn 正常完成。
- 定义 session 超时、主动关闭、可恢复 busy 和协议错误的收口方式。

### 2.2 非目标

- 不定义 Client UI 状态机。
- 不定义 Server 内部状态机。
- 不规定 ASR、Agent、TTS、音频播放、录音、VAD、回声消除或 provider 的具体实现。
- 不规定某个特定硬件、固件、服务端产品或部署形态。
- 不要求本文协议与现有实现协议完全一致；本文是后续 Client / Server 实现需求的抽象源。

## 3. 角色与业务模型

| 名称 | 含义 |
|---|---|
| `Client` | 发起 WebSocket 连接的一方；声明能力、持续上传输入音频、接收文本和二进制音频输出、请求关闭 session。 |
| `Server` | 接受 WebSocket 连接的一方；校验能力、创建和管理 session、识别有效人声、分配 turn、处理输入并下发输出。 |
| `Connection` | 一次 WebSocket 连接。它是传输层承载。 |
| `Session` | 一次 AI 会话。`session_start` 成功后自动开启，默认与当前 connection 绑定。 |
| `Turn` | Server 识别到有效人声后开启的一次输入输出轮次。 |
| `Wake Start` | Client 本地唤醒发生后通知 Server 可进行冷启动或预热的业务信号；不创建 session，不创建 turn，也不定义音频边界。 |
| `Input audio stream` | session active 期间 Client 持续上行的 binary audio frame 序列。 |
| `Output context` | Server 正在下发的一轮输出上下文，包含 `output_text` 和 binary output audio。 |
| `Turn replacement` | 新 `turn_new` 在旧 turn `turn_done` 前到达时，旧 turn 被新 turn 隐式取代。 |

## 4. WebSocket connection 与 session 管理规则

### 4.1 建立规则

- Client 连接 WebSocket 后，第一帧 MUST 是 `session_start`。
- Server 接受 `session_start` 后 MUST 返回 `session_start_ack`。
- `session_start_ack.accepted=true` 表示：
  - WebSocket connection 已进入协议可用状态。
  - AI session 已开启。
  - Client 可以发送 `wake_start` 通知本地唤醒。
  - Client MUST 在成功发送 `wake_start` 后才能开始发送 binary input audio。
- 本协议不定义独立 `connect` 消息；WebSocket connect 仅表示传输层连接建立。

### 4.2 绑定规则

- 默认一个 WebSocket connection 同一时刻绑定一个 active session。
- `session_id` 由 Server 在 `session_start_ack` 中返回。
- Client 后续 JSON message SHOULD 携带 `session_id`；binary input audio 默认归属当前 active session。
- Server 下发的 session / turn 相关 JSON message MUST 携带 `session_id`。
- Client 使用当前 WebSocket connection、`session_id` 和 `turn_id` 保护当前上下文；`connection_id` 不作为对外协议字段。
- WebSocket connection 断开时，Server MUST 结束或回收该 connection 绑定的 session。

### 4.3 关闭规则

- 任一方需要关闭 session 时，发送 `session_close`。
- `session_close` 是单向通知，不要求对方 ACK。
- 发送 `session_close` 的一方 MAY 随后主动关闭 WebSocket。
- 收到 `session_close` 的一方 MUST 先校验 `session_id` 是否归属当前 active session。
- 只有 `session_id` 非空且等于当前 active session 时，接收方才停止使用该 session 继续收发业务数据，并准备处理 WebSocket close。
- active session 收到 `session_id` 缺失、为空或不等于当前 active session 的 `session_close` 时，MUST 返回 `error(code="session_id_mismatch", scope="session")`，并且 MUST NOT 关闭或清理当前 active session。

### 4.4 Server 超时规则

Server MAY 因以下原因关闭 session：

| reason | 默认阈值 | 含义 |
|---|---:|---|
| `input_audio_idle_timeout` | 45s | session active 后连续 45 秒没有收到 Client 上传的 binary input audio。 |
| `no_voice_timeout` | 45s | session active 后持续收到输入音频，但连续 45 秒没有识别到有效人声。 |

Server 超时推荐事件顺序：

```text
session_close(reason=...) -> WebSocket close
```

### 4.5 Client 超时规则

Client MAY 因以下原因关闭 session：

| reason | 默认阈值 | 含义 |
|---|---:|---|
| `server_message_timeout` | 60s | session active 后连续 60 秒没有收到 Server 的任何 text 或 binary frame。 |

Client 超时推荐事件顺序：

```text
session_close(reason=server_message_timeout) -> WebSocket close
```

## 5. 传输约定

- WebSocket text frame 承载 JSON message。
- WebSocket binary frame 承载输入音频或输出音频。
- JSON message MUST 是 JSON object，且 MUST 包含 `type`。
- WebSocket connect 后第一帧 MUST 是 `session_start`。
- `session_start_ack` 后，Client MAY 发送 `wake_start` 表达本地唤醒已发生。
- binary input audio MUST 发生在同一 session 的 `wake_start` 之后。
- Server 在 `wake_start` 前收到 binary input audio 时 MUST 返回 `error(code="binary_before_wake")`，严重时 MAY 随后 `session_close(reason="protocol_error")`。
- Server 下发 binary output audio 时不携带 JSON metadata，归属由当前 active output context 决定。
- `output_text` 是独立文本消息，不规定 binary output audio 的开始、结束或同步边界。
- 同一 connection 内 frame 顺序 MUST 可解释。
- 所有 JSON message SHOULD 携带 `trace_id`，用于日志关联。
- 本协议不定义应用层 JSON `ping` / `pong`。
- WebSocket 原生 ping/pong 控制帧属于传输层实现细节，不作为本文业务消息。
- session 保活主要依赖持续音频上行、Server 下发的 text/binary frame 和超时规则；没有消息则按超时断开。

## 6. 通用字段与 ID 模型

| 字段 | 类型 | 必填 | 含义 |
|---|---:|---:|---|
| `type` | string | 是 | 消息类型。 |
| `trace_id` | string | 否 | 一次端到端请求或调试链路 ID。 |
| `client_id` | string | 按消息 | Client 实例身份。 |
| `session_id` | string | 按消息 | Server 为当前 AI session 分配或确认的 ID。 |
| `turn_id` | string | 按消息 | Server 为一次输入输出轮次分配的 ID。 |
| `chunk_index` | integer | 按消息 | 同一 turn 内的输出分片序号。 |
| `timestamp_ms` | integer | 否 | 发送方本地时间戳，单位 ms。 |

ID 规则：

- `session_id` MUST 由 Server 在 `session_start_ack` 中返回。
- `turn_id` MUST 由 Server 在 `turn_new` 中分配并返回。
- Server 下发的 turn 相关 JSON message MUST 带上 `session_id` 和 `turn_id`。
- Client MUST 使用当前 WebSocket connection、`session_id` 和 `turn_id` 丢弃不属于当前上下文的迟到消息。

## 7. 媒体配置

`session_start` 中声明 Client 支持的输入/输出音频能力。

```json
{
  "media_type": "audio",
  "format": "pcm_s16le",
  "sample_rate": 16000,
  "channels": 1,
  "bits_per_sample": 16
}
```

字段含义：

| 字段 | 含义 |
|---|---|
| `media_type` | 媒体类型；AI 语音会话主路径为 `audio`。 |
| `format` | payload 编码格式。 |
| `sample_rate` | 采样率。 |
| `channels` | 声道数。 |
| `bits_per_sample` | 位深。 |
| `extra` | 可选扩展 object；协议层不解释具体 provider 参数。 |

Server MUST 在 `session_start_ack` 中确认 Client 声明的固定 `input_media_config` 和 `output_media_config`。本协议未来可以扩展为媒体能力选择，但当前 ESP32 Client 实现只接受固定设备 media profile 的确认；Server 返回不同 profile 时 Client MUST 按 `protocol_error` 收口。

## 8. 消息总表

### 8.1 Client → Server

| 消息 | 用途 | 合法回复 |
|---|---|---|
| `session_start` | 建立协议 session、声明固定媒体配置。 | `session_start_ack` 或 `error` + `session_close` |
| `wake_start` | session active 后通知 Server 本地唤醒已发生，可进行冷启动或预热。 | 无 ACK 要求；Server 可继续等待 binary input audio，或在忙时返回 `error(code="server_busy")` |
| binary input audio | `wake_start` 后持续上传音频。 | 无逐帧回复；Server 识别有效人声后下发 `turn_new` |
| `session_close` | Client 请求或通知结束当前 session。 | 无 ACK 要求；双方随后关闭 WebSocket |
| `error` | Client 上报协议错误或诊断错误，例如 `session_id_mismatch`。 | 无 ACK 要求；是否关闭 session 由错误语义决定 |

### 8.2 Server → Client

| 消息 | 用途 |
|---|---|
| `session_start_ack` | 确认 session 开启、返回 session ID 与固定媒体配置确认结果。 |
| `turn_new` | Server 识别到有效人声后开启新 turn，并分配 `turn_id`。 |
| `output_text` | 可展示文本输出，不代表二进制输出边界。 |
| binary output audio | 二进制音频输出。 |
| `turn_done` | 当前 turn 正常完成。 |
| `session_close` | Server 请求或通知结束当前 session。 |
| `error` | 协议错误或业务错误。 |

## 9. Client → Server 消息定义

### 9.1 `session_start`

WebSocket connect 后的第一帧。声明 Client 身份、协议版本和固定媒体配置。Server 接受后即开启 session。

```json
{
  "type": "session_start",
  "protocol_version": "ai-session-ws/1",
  "client_id": "client_001",
  "trace_id": "trace_001",
  "input_media_config": {
    "media_type": "audio",
    "format": "pcm_s16le",
    "sample_rate": 16000,
    "channels": 1,
    "bits_per_sample": 16
  },
  "output_media_config": {
    "media_type": "audio",
    "format": "pcm_s16le",
    "sample_rate": 16000,
    "channels": 1,
    "bits_per_sample": 16
  }
}
```

字段：

| 字段 | 必填 | 含义 |
|---|---:|---|
| `protocol_version` | 是 | 协议版本。 |
| `client_id` | 是 | Client 实例身份。 |
| `input_media_config` | 是 | Client 将上传的输入音频格式。 |
| `output_media_config` | 是 | Client 可接收的输出音频格式。 |

合法回复：

- `session_start_ack(accepted=true)`。

错误回复：

- `error(code="expected_session_start")`：第一帧不是 `session_start`。
- `error(code="unsupported_protocol_version")`。
- `error(code="invalid_media_config")`。
- 严重错误后 Server MAY 下发 `session_close(reason="protocol_error")` 并关闭 WebSocket。

### 9.2 `wake_start`

`session_start_ack.accepted=true` 后，Client 在本地唤醒发生时发送该消息，通知 Server 可进行冷启动或预热。

```json
{
  "type": "wake_start",
  "session_id": "sess_001",
  "trace_id": "trace_002",
  "reason": "wake_word",
  "cold_start_warmup": true
}
```

字段：

| 字段 | 必填 | 含义 |
|---|---:|---|
| `session_id` | 是 | 当前 active AI session。 |
| `reason` | 否 | 唤醒原因，例如 `wake_word`、`manual`。 |
| `cold_start_warmup` | 否 | Client 是否希望 Server 执行冷启动或预热；默认由 Server 自行决定。 |

约束：

- `wake_start` MUST 只在 session active 后发送。
- `wake_start` 不创建 AI session，不替代 `session_start`，不分配 `session_id`。
- `wake_start` 不创建 Turn，不分配 `turn_id`。
- `wake_start` 是 binary input audio 的协议前置条件；Client 成功发送 `wake_start` 后才可通过 binary frame 持续上传 PCM。
- `wake_start` 不创建独立 input stream，不定义 binary input audio 的结束边界，也不定义 binary output audio 的开始、结束或同步边界。
- `wake_start` 不要求 ACK；Server 可通过后续 `turn_new`、`output_text` 或 binary output audio 自然体现处理结果。
- Server 暂时无法预热时 MAY 返回 `error(code="server_busy", retryable=true, scope="session")`，session 保持可用。
- `wake_start` 不计入 `input_audio_idle_timeout` 的 binary input audio。

### 9.3 binary input audio

`session_start_ack.accepted=true` 且同一 session 的 `wake_start` 已成功发送后，Client 持续发送 binary frame 作为输入音频。

约束：

- binary input audio MUST 发生在同一 session 的 `wake_start` 之后。
- binary input audio MUST 符合 `session_start_ack.input_media_config`。
- Server 不需要逐帧回复。
- Server 识别到有效人声输入后，MUST 下发 `turn_new`，并为该 turn 分配 `turn_id`。
- Server 在任意阶段识别到新的有效人声输入时，MAY 下发新的 `turn_new`。
- 没有 active session 时收到 binary input audio，Server MUST 返回 `error(code="session_not_started")`。
- active session 中尚未收到 `wake_start` 时收到 binary input audio，Server MUST 返回 `error(code="binary_before_wake")`。

### 9.4 `session_close`

Client 通知结束当前 AI session。Client 发送该消息后 MAY 直接关闭 WebSocket，不等待 Server ACK。

```json
{
  "type": "session_close",
  "session_id": "sess_001",
  "trace_id": "trace_006",
  "reason": "client_request"
}
```

常见 `reason`：

| reason | 含义 |
|---|---|
| `client_request` | Client 主动请求结束 session。 |
| `server_message_timeout` | Client 在默认 60 秒内没有收到 Server 的任何消息。 |
| `client_internal_error` | Client 本地音频、状态或资源错误导致当前 session 无法继续。 |
| `protocol_error` | Client 判定协议错误并收口 session。 |

错误回复：

- 本协议不要求 `session_close` 的 ACK 或错误回复。

## 10. Server → Client 消息定义

### 10.1 `session_start_ack`

确认 session 开启，并返回 session ID 与固定媒体配置确认结果。

```json
{
  "type": "session_start_ack",
  "accepted": true,
  "client_id": "client_001",
  "session_id": "sess_001",
  "trace_id": "trace_001",
  "input_media_config": {
    "media_type": "audio",
    "format": "pcm_s16le",
    "sample_rate": 16000,
    "channels": 1,
    "bits_per_sample": 16
  },
  "output_media_config": {
    "media_type": "audio",
    "format": "pcm_s16le",
    "sample_rate": 16000,
    "channels": 1,
    "bits_per_sample": 16
  }
}
```

约束：

- `accepted=true` 后 session active。
- Client 必须先发送 `wake_start`，再持续发送 binary input audio。

### 10.2 `turn_new`

Server 识别到有效人声输入后，开启新的 turn，并分配 `turn_id`。

```json
{
  "type": "turn_new",
  "session_id": "sess_001",
  "turn_id": "turn_002",
  "trace_id": "trace_008",
  "data": {
    "text": "你能讲个笑话吗",
    "confidence": 0.91
  }
}
```

字段：

| 字段 | 含义 |
|---|---|
| `data.text` | Server 识别到的输入文本或等价语义结果。 |
| `data.confidence` | 有效人声或语义识别置信度，取值范围由实现定义。 |

约束：

- `turn_new` MUST 携带 `session_id` 和 `turn_id`。
- `turn_new` 表示后续 turn 相关消息默认归属该 `turn_id`。
- 如果旧 turn 尚未 `turn_done`，新的 `turn_new` MUST 隐式取代旧 turn。
- Client MUST 丢弃被取代旧 turn 的迟到 `output_text` 和 `turn_done`。
- Server MUST NOT 在新的 `turn_new` 后继续发送被取代旧 turn 的 binary output audio。
- Server SHOULD 避免在 `turn_new` 后继续发送被取代旧 turn 的任何输出。
- `turn_new` 不关闭 session，也不关闭 WebSocket。

### 10.3 `output_text`

Server 下发可展示文本。它只表示文本输出，不表示 binary output audio 边界。

```json
{
  "type": "output_text",
  "session_id": "sess_001",
  "turn_id": "turn_002",
  "trace_id": "trace_009",
  "chunk_index": 0,
  "text": "当然可以，给你讲一个短笑话。"
}
```

约束：

- `output_text` MAY 先于、晚于或穿插于 binary output audio 到达。
- 一个 turn MAY 有多个 `output_text`。
- `chunk_index` 在同一 turn 内 SHOULD 单调递增。
- Client 接收 `output_text` 用于文本展示；协议不要求 Client 将其作为音频播放开始或结束信号。
- 文本与音频的同步性由 Server 输出策略自行控制。

### 10.4 binary output audio

Server 通过 binary frame 下发二进制音频输出。

约束：

- binary output audio MUST 属于当前 active output context。
- binary output audio MUST 按 `session_start_ack.output_media_config` 解释。
- binary output audio 不携带 JSON metadata。
- Client MUST 在收到新 `turn_new`、当前 turn 的 `turn_done`、`session_close` 或 WebSocket close 后停止接收旧 output context。

### 10.5 `turn_done`

当前 turn 正常完成。

```json
{
  "type": "turn_done",
  "session_id": "sess_001",
  "turn_id": "turn_002",
  "trace_id": "trace_010",
  "output_text_chunks": 1,
  "output_binary_chunks": 3
}
```

约束：

- `turn_done` 表示该 `turn_id` 的逻辑输出正常完成。
- `turn_done` 不等同于 WebSocket close。
- `turn_done` 不结束 session。
- `turn_done` 后 Client 继续持续发送 audio；Server 可继续识别后续有效人声并下发新的 `turn_new`。
- 如果该 turn 已被新的 `turn_new` 取代，Client MUST 丢弃迟到的 `turn_done`。

### 10.6 `session_close`

Server 通知结束当前 AI session。Server 发送该消息后 MAY 直接关闭 WebSocket，不等待 Client ACK。

```json
{
  "type": "session_close",
  "session_id": "sess_001",
  "trace_id": "trace_013",
  "reason": "input_audio_idle_timeout"
}
```

常见 `reason`：

| reason | 含义 |
|---|---|
| `client_request` | Client 主动请求结束 session。 |
| `server_message_timeout` | Client 在默认 60 秒内没有收到 Server 的任何消息。 |
| `input_audio_idle_timeout` | Server 在默认 45 秒内没有收到 Client 上传的 binary input audio。 |
| `no_voice_timeout` | Server 在默认 45 秒内没有从输入音频中识别到有效人声。 |
| `server_shutdown` | Server 正在关闭或迁移，主动结束 session。 |
| `protocol_error` | 任一方判定协议错误并收口 session。 |
| `internal_error` | Server 内部错误导致 session 收口。 |

约束：

- `session_close` 表示该 `session_id` 不再接受新的业务输入或输出。
- `session_close` MUST 携带当前 active session 的非空 `session_id`。
- `session_close` 不要求对方 ACK。
- `session_close` 后发送方 MAY 主动关闭 WebSocket。
- 收到 `session_close` 的一方 MUST 先校验 `session_id`。
- 如果 `session_id` 等于当前 active session，接收方 MUST 停止当前 output context，并停止继续使用该 session。
- 如果 `session_id` 缺失、为空或不等于当前 active session，接收方 MUST 返回 `error(code="session_id_mismatch", scope="session")`，并且 MUST NOT 关闭或清理当前 active session。

### 10.7 `error`（双向）

统一错误消息。Server 可用它下发协议错误或业务错误；Client 也可用它上报无法应用到当前 active session 的协议错误。

```json
{
  "type": "error",
  "code": "session_not_started",
  "message": "session is not started",
  "retryable": false,
  "scope": "session",
  "session_id": "sess_001",
  "turn_id": "turn_002",
  "trace_id": "trace_014"
}
```

字段：

| 字段 | 必填 | 含义 |
|---|---:|---|
| `code` | 是 | 稳定错误码。 |
| `message` | 是 | 面向日志或调试的错误说明。 |
| `retryable` | 是 | 是否可重试。 |
| `scope` | 是 | 错误作用域：`connection`、`session`、`turn`。 |

常见错误码：

| code | scope | 含义 |
|---|---|---|
| `invalid_json` | connection | text frame 不是合法 JSON object。 |
| `expected_session_start` | connection | 第一帧不是 `session_start`。 |
| `unsupported_protocol_version` | connection | 协议版本不支持。 |
| `invalid_media_config` | connection | 媒体配置不合法或不支持。 |
| `unsupported_message_type` | connection | 未知消息类型。 |
| `server_busy` | session | Server 暂时繁忙，session 保持可用。 |
| `session_not_started` | session | 尚无 active session。 |
| `session_id_mismatch` | session | 消息 session 与 active session 不匹配。 |
| `binary_before_wake` | session | active session 中尚未收到 `wake_start` 就收到 binary input audio。 |
| `invalid_binary_input` | session | binary input audio 不符合已确认的固定媒体格式。 |
| `turn_not_found` | turn | 指定 turn 不存在或已结束。 |
| `internal_error` | connection | Server 内部错误。 |


## 11. 协议数据流

```text
WebSocket connect
  -> session_start
  -> session_start_ack(session active)
  -> wake_start
  -> binary input audio...
  -> turn_new(turn_id)
  -> output_text
  -> binary output audio...
  -> turn_done
  -> binary input audio...
  -> next turn_new(turn_id)
  -> output_text / binary output audio / turn_done
  -> session_close
  -> WebSocket close
```

## 12. 迟到消息与旧上下文处理

Client MUST 使用以下规则保护当前会话：

- 如果当前 WebSocket connection 已不是发起该 session 的连接，MUST 丢弃。
- 如果非关闭类消息 `session_id` 不匹配当前 session，MUST 丢弃；对于明确携带错误 `session_id` 的 session-scope `error`，接收方 SHOULD 返回 `error(code="session_id_mismatch", scope="session")` 以便观测，但 MUST NOT 关闭或清理当前 active session。
- 如果 `session_close` 的 `session_id` 缺失、为空或不匹配当前 session，MUST 返回 `error(code="session_id_mismatch", scope="session")`，并且 MUST NOT 关闭或清理当前 active session。
- 如果消息 `turn_id` 不匹配当前 active turn，MUST 丢弃。
- 如果收到新的 `turn_new`，MUST 将该 `turn_id` 作为新的 active turn，并停止接收旧 output context。
- 如果旧 turn 的 `output_text` 或 `turn_done` 在新 `turn_new` 后到达，MUST 丢弃。
- 如果 binary output audio 到达时没有 active output context，MUST 丢弃或进入协议错误处理。
- 如果 WebSocket 重连产生新的 connection，旧 connection 的迟到消息 MUST 被忽略。

Server SHOULD 使用以下规则保护协议一致性：

- 同一 session 内同一时刻只允许一个 active output context。
- 发送新的 `turn_new` 后，MUST 停止发送旧 turn 的 binary output audio，并 SHOULD 停止或收口旧 turn 的其他输出。
- session 已关闭后，MUST 拒绝该 session 的新 binary input audio。

## 13. 关键设计约束

- `session_start_ack.accepted=true` 即表示 session 已开启。
- WebSocket 连接只表示传输层已建立；协议 session 由 `session_start` 创建。
- Client 本地唤醒后的冷启动或预热通知使用 `wake_start`。
- `wake_start` 不创建 session、不创建 turn；它是 binary input audio 的前置条件，但不定义独立 input stream 或输出音频边界，也不计入 binary input audio idle 统计。
- 协议层不定义额外的输入流开始/结束 JSON 消息，也不定义显式 turn 取消 JSON 消息。
- Client 在 session active 且 `wake_start` 后持续上行 binary input audio。
- Server 负责从持续音频流中识别有效人声、分配 `turn_id`、发送 `turn_new`。
- `turn_new` 是新 turn 的强边界；如果旧 turn 尚未 `turn_done`，旧 turn 被隐式取代。
- 同一 `session_id` 内同一时刻只允许一个 active output context。
- `output_text` 只代表可展示文本，不代表音频或二进制输出边界。
- binary output audio 不携带 metadata，按当前 active output context 解释。
- `turn_done` 是一次 turn 的正常完成信号，不等同于 WebSocket close。
- `session_close` 是 AI session 结束信号；发送方不等待 ACK，可随后关闭 WebSocket。
- 本协议不定义应用层 JSON `ping` / `pong`；WebSocket 原生 ping/pong 控制帧属于传输层实现细节。
- 保活和断开由持续音频上行、Server text/binary frame 和超时规则共同决定；没有消息则按超时断开。
- Server 对不可识别消息返回 `error(code="unsupported_message_type")`；严重协议错误可随后 `session_close(reason="protocol_error")`。
- `error(code="server_busy", retryable=true, scope="session")` 表示 Server 暂时繁忙但 session 保持可用；Client MAY 保持 WebSocket 并继续后续会话。


## 14. 后续映射

本文是抽象协议。落地实现时需要另行产出：

- Client 实现需求：如何建立连接、如何持续上传音频、如何处理输出音频、如何处理迟到消息。
- Server 实现需求：如何维护 connection/session/turn、如何从持续音频识别有效人声、如何生成输出。
- 兼容迁移表：当前实现协议消息如何映射到本文抽象协议。
