# app 层业务需求

本文定义 `cloud_new/app` 的业务职责。app 层位于设备 WebSocket 连接和 `VoicePipeline` 之间，负责真实 WebSocket server 入口、设备连接入口、单设备连接拥有、设备协议收发和对象组装。

```text
ESP32 Device
  -> WebSocket server
  -> Gateway accept/connect
    -> DeviceSession owns websocket
      -> VoicePipeline
        -> ASR / Agent / TTS clients
```

## 1. app 层定位

app 层负责：

1. 接收设备连接并完成第一条 `connect` 握手。
2. 校验本次连接的 `device_id`、`input_audio_config` 和 `output_audio_config`。
3. 为每个设备连接创建独立 `DeviceSession` 和 `VoicePipeline`。
4. 由 `DeviceSession` 拥有连接后续收发，处理 `connect_ack / hello / audio / cancel / end`。
5. 将 `VoicePipeline` 输出封装成设备协议 JSON/binary 下发。
6. 保证下行协议不暴露 `agent_session_key`。
7. 在真实 server 启动前检查本地外部依赖服务是否可用，例如 Hermes gateway 和 GPT-SoVITS API。

app 层不负责：

1. 不保存跨进程设备记忆、聊天历史、长期记忆或 provider key。
2. 不实现 HTTP API、Web 管理页面或通用 RPC 框架。
3. 不让 provider client 感知 WebSocket 或设备状态。
4. 不让 pipeline/provider 拼设备协议 JSON。
5. 不做输出 buffer、强实时 provider kill 或跨设备复杂调度。
6. 不在主链路引入 `user_id / profile_id / guest_user_id`。
7. 不在 provider client、pipeline 或 DeviceSession 内启动外部服务。

## 2. WebSocket server 业务需求

WebSocket server 是真实网络入口，只负责监听连接并把具体 WebSocket connection 适配为 `GatewayWebSocket`。

server 负责：

1. 使用 `websockets` 监听 `host:port`。
2. 将 text frame 解析为 JSON。
3. 将 binary frame 作为音频 bytes。
4. 把连接交给 `Gateway.handle_device_ws()`。
5. 非法 frame 或非法 JSON 返回最小 error JSON 并关闭连接。

server 不负责：

1. 不处理 `connect / hello / audio / cancel / end` 业务语义。
2. 不直接调用 ASR / Agent / TTS provider。
3. 不保存 session，不生成 session id。
4. 不做 TLS、认证、限流、健康检查和后台守护。

运行依赖：

```bash
python3 -m pip install websockets
```

### 2.1 runtime preflight

真实 server 启动前必须检查当前配置依赖的本地外部服务：

1. Agent 使用本地 Hermes/OpenAI-compatible endpoint 时，检查 `127.0.0.1:8645`。
2. TTS 使用 `gpt_sovits_api` 时，检查 `127.0.0.1:9880`。
3. 服务未启动时默认 fail fast，避免第一次设备请求才暴露 `ConnectionRefusedError`。
4. 开发环境允许设置 `PIXEL_SOUL_APP_AUTO_START_DEPS=1`，由 app runtime 调用 `cloud_new/scripts` 下的启动脚本。
5. Hermes 实例名来自 Agent config 的 `hermes.profile`，例如 `deepseek-v4-flash`；runtime 通过 `HERMES_PROFILE` 传给 Hermes CLI 脚本。
6. 自动启动脚本成功返回后，runtime 需要短时间等待并重试端口检查，避免服务启动慢导致误判失败。
7. app 退出时只停止本次 runtime 自动拉起的服务；启动前已经存在的 Hermes/GPT-SoVITS 不由 app 强制关闭。
8. runtime preflight 只属于 app/server 启动边界，不下沉到 clients、pipeline 或 DeviceSession。

可手工检查：

```bash
bash cloud_new/scripts/check_cloud_new_runtime.sh
HERMES_PROFILE=deepseek-v4-flash bash cloud_new/scripts/start_hermes_gateway.sh
HERMES_PROFILE=deepseek-v4-flash bash cloud_new/scripts/stop_hermes_gateway.sh
```

## 3. Gateway 业务需求

Gateway 是设备连接入口，不是业务消息中转层。MVP 只实现框架无关核心入口。

Gateway 负责：

1. 接收新的 WebSocket 连接。
2. 读取第一条 `connect` JSON。
3. 校验 `device_id`、`input_audio_config` 和 `output_audio_config`。
4. 通过 app factory 创建 `DeviceSession` 并绑定当前 WebSocket transport。
5. 将 `connect` 交给 `DeviceSession.run(connect)`。
6. `run()` 返回后，从运行期 dict 移除该 `device_id`。

Gateway 不负责：

1. 不处理 `hello / audio / cancel / end`。
2. 不直接调用 ASR / Agent / TTS provider。
3. 不执行 `pre_agent_router`。
4. 不生成 `session_id / turn_id / agent_session_key`。
5. 不保存聊天历史、长期记忆或 provider key。
6. 不做 CSV 设备记忆；只服务当前进程内连接。

### 3.1 connect 握手

`connect` 是 Gateway 唯一必须理解的设备业务消息。它表示设备尝试建立 Cloud 连接，并携带本次连接的设备身份和音频能力；它不启动 AI session，也不代表注册设备。

```json
{
  "type": "connect",
  "device_id": "device_aabbccddeeff",
  "input_audio_config": {
    "format": "pcm_s16le",
    "sample_rate": 24000,
    "channels": 1,
    "bits_per_sample": 16
  },
  "output_audio_config": {
    "format": "pcm_s16le",
    "sample_rate": 16000,
    "channels": 1,
    "bits_per_sample": 16
  }
}
```

处理流程：

```text
websocket connected
  -> Gateway read connect
  -> validate device_id/input_audio_config/output_audio_config
  -> create DeviceSession(device_id, audio_config, websocket transport)
  -> await DeviceSession.run(connect)
  -> cleanup sessions[device_id]
```

### 3.2 Gateway 校验

Gateway 创建 `DeviceSession` 前校验：

1. `device_id` 必须符合 `device_aabbccddeeff` 格式：`device_` 前缀 + 12 位小写十六进制 MAC。
2. `input_audio_config.format` 只支持 `wav` 或 `pcm_s16le`。
3. `output_audio_config.format` 只支持 `pcm_s16le`。
4. input/output `sample_rate` 均只支持 `16000 / 24000 / 48000`。
5. input/output `channels` 均只支持 `1`。
6. input/output `bits_per_sample` 均只支持 `16`。
7. 当前推荐设备上行使用 `pcm_s16le / 24000Hz / mono / 16-bit`，下行按 `output_audio_config` 返回。

不支持配置时，Gateway 直接下发协议 error 并关闭连接，不创建 `DeviceSession`。

### 3.3 Gateway 连接生命周期

MVP 规则：

1. Cloud 不持久记录设备；`device_id` 只用于当前进程内连接映射。
2. 同一 `device_id` 对应的 `DeviceSession` 仍存在时，先创建新 `DeviceSession`；创建成功后再关闭旧连接并替换。
3. `DeviceSession.run()` 返回表示该设备连接已经结束。
4. Gateway 在 `finally` 中移除 `sessions[device_id]`；如果旧 session 延迟结束且 dict 中已经是新 session，不得误删新 session。
5. Gateway 不恢复旧 active session，不保存跨进程状态。

## 4. DeviceSession 业务需求

DeviceSession 是单设备连接 owner。Gateway 校验第一条 `connect` 后，DeviceSession 拥有该设备 WebSocket 连接，并负责后续设备业务消息。

DeviceSession 负责：

1. 持有 `device_id / active_session_id / agent_session_key / current_turn_id`；其中 `active_session_id / current_turn_id` 来自设备上行。
2. 创建时绑定 `DeviceAudioConfig`，MVP 不提供 `set_audio_config()`。
3. 发送 `connect_ack`。
4. 接收并处理 `hello / audio / cancel / end`。
5. 调用 `VoicePipeline.transcribe_audio()`、`run_text_turn()`、`run_wake_turn()`。
6. 生成数据后直接通过 WebSocket transport 异步发送 JSON 和 binary。
7. 保证任何下行内容不包含 `agent_session_key`。
8. 持有一个常驻 `voice_worker`，wake/audio 都交给 worker 串行执行。

DeviceSession 不负责：

1. 不 accept WebSocket。
2. 不校验设备认证。
3. 不保存跨进程设备记忆。
4. 不直接调用 provider client，必须通过 `VoicePipeline`。
5. 不保存聊天历史或长期记忆。

### 4.1 connect

`connect` 表示设备尝试建立本次 Cloud 连接。它不是注册，不创建 active session，也不触发冷启动问候。

Gateway 已完成：

1. 读取 WebSocket 第一条 JSON。
2. 校验 `type == "connect"`。
3. 校验 `device_id`、`input_audio_config` 和 `output_audio_config`。
4. 创建当前进程内的 `DeviceSession`。
5. 将 `connect_payload` 交给 `DeviceSession.run(connect_payload)`。

DeviceSession 必须完成：

1. 确认 `connect_payload.device_id` 与当前 `device_id` 一致。
2. 发送 `connect_ack`，回显本次生效的 `input_audio_config / output_audio_config`。
3. 不生成 `active_session_id / agent_session_key / turn_id`。
4. 不持久化设备信息。
5. 不读取或修改长期配置。

```json
{
  "type": "connect_ack",
  "device_id": "device_aabbccddeeff",
  "accepted": true,
  "input_audio_config": {
    "format": "pcm_s16le",
    "sample_rate": 24000,
    "channels": 1,
    "bits_per_sample": 16
  },
  "output_audio_config": {
    "format": "pcm_s16le",
    "sample_rate": 16000,
    "channels": 1,
    "bits_per_sample": 16
  }
}
```

`connect` 失败只关闭本次 WebSocket 连接，不影响其他设备连接。

### 4.2 hello

`hello` 表示设备进入 AI Footer。

规则：

```json
{
  "type": "hello",
  "session_id": "sess_xxx",
  "cold_start_warmup": true
}
```

规则：

1. `session_id` 必填，必须是非空字符串，由设备生成。
2. 首次有效 `hello` 创建 active session，Cloud 采用设备侧 `session_id`。
3. 派生 Cloud 内部 `agent_session_key`，只传给 Agent，不下发设备。
4. 默认触发冷启动问候，生成 `wake_greeting` 音频。
5. 已 active 且 `session_id` 相同时重复 `hello` 只返回 `hello_ack(started=false)`。
6. 已 active 但 `session_id` 不同时返回 `session_id_mismatch`。
7. 缺失或非法 `session_id` 返回 `invalid_hello`。

### 4.3 audio

`audio` 使用两帧上行：先 JSON metadata，再紧随 binary audio。

```json
{
  "type": "audio",
  "session_id": "sess_xxx",
  "turn_id": "turn_xxx",
  "audio_format": "pcm_s16le",
  "sample_rate": 24000,
  "channels": 1,
  "bits_per_sample": 16,
  "actual_bytes": 32000,
  "duration_ms": 1000
}
```

规则：

1. 未 `hello` 时返回 `session_not_started`。
2. `turn_id` 必填，必须是非空字符串，由设备生成。
3. `session_id` 可选；如果提供，必须匹配当前 active session。
4. voice worker 正忙或已有 pending job 时返回 `voice_pipeline_busy`。
5. `actual_bytes` 与 binary 长度不一致时返回 `invalid_audio_metadata`。
6. `audio_format / sample_rate / channels / bits_per_sample` 必须匹配 `DeviceAudioConfig.input`，否则返回 `invalid_audio_metadata`。
7. audio metadata 后等待 binary 超时或断开时返回 `audio_binary_missing`，不进入 ASR。
8. audio metadata 被拒绝但设备可能已紧随发送 binary 时，Cloud best-effort 读取并丢弃该 binary，避免下一轮协议流错位。
9. ASR 空文本、provider busy、Agent/TTS 错误转成 error JSON。
10. `tts_provider_busy` 直接结束本轮 turn，由外部决定是否重试。
11. `recv_loop` 不等待 audio turn 完成，收到 audio 后只投递给 `voice_worker`。
12. `voice_worker` 正在执行 wake/audio 时，暂停连接 idle timeout，避免长 ASR/Agent/TTS 被误判为空闲。

### 4.4 cancel

`cancel` 用于取消当前 AI 等待、TTS 下行或设备侧播放状态，但保留 active session。它和 `end` 不同：`end` 会结束 session 并关闭连接，`cancel` 只是结束当前 turn/播放等待，方便设备随后继续上传新 audio。

```json
{
  "type": "cancel",
  "session_id": "sess_xxx",
  "turn_id": "turn_xxx",
  "reason": "barge_in"
}
```

规则：

1. `session_id` 必填，必须匹配当前 active session。
2. `turn_id` 可选；当前有 running turn 且传入 `turn_id` 不匹配时返回 `turn_id_mismatch`。
3. 当前有 wake/audio job 时，设置 `VoicePipeline.set_cancel_requested(True)`，丢弃 pending job，取消并重启常驻 `voice_worker`。
4. 当前没有 running job 时，按设备侧播放/等待取消处理，返回 no-op 成功事件。
5. 成功后下发 `turn_cancelled`，active session 保留。

```json
{
  "type": "event",
  "event": "turn_cancelled",
  "session_id": "sess_xxx",
  "turn_id": "turn_xxx",
  "reason": "barge_in"
}
```

### 4.5 end / disconnect / idle timeout

`end` 清理当前 active session 并关闭连接。WebSocket 断开或等待下一条设备消息超时时，`run()` 做 best-effort cleanup。它不是强杀底层模型推理。

规则：

1. 设备上行 `end.session_id` 必填，必须匹配当前 active session。
2. 缺失或非法 `session_id` 返回 `invalid_end`，不结束 session。
3. `session_id` 不匹配时返回 `session_id_mismatch`，不结束 session。
4. 合法 `end` 会清空 `active_session_id / agent_session_key / current_turn_id`。
5. 如当前 turn 正在执行，设置 `VoicePipeline.set_cancel_requested(True)` 并取消 `voice_worker` task。
6. 发送 `session_ended` event。
7. idle timeout 或连接替换时，下发 `disconnect` reason。
8. cleanup 路径下的 `session_ended / disconnect / close` 发送都是 best-effort；发送失败不影响内部清理完成。

```text
等待下一条设备消息超时
  -> best-effort end active session
  -> send disconnect(reason="idle_timeout")
  -> close websocket
  -> run() 返回
```

pipeline 正在执行时不承诺强实时取消 provider 请求；已取消 turn 的迟到 chunk 必须丢弃。

### 4.6 下行消息

MVP event：

- `session_started`
- `session_ended`
- `device_control`
- `turn_cancelled`

音频下行固定为 JSON metadata 后紧跟 PCM binary：

```json
{
  "type": "audio_chunk",
  "session_id": "sess_xxx",
  "turn_id": "turn_xxx",
  "kind": "reply",
  "audio_format": "pcm_s16le",
  "sample_rate": 24000,
  "channels": 1,
  "bits_per_sample": 16,
  "bytes_len": 3200
}
```

error JSON 保持最小字段：

```json
{
  "type": "error",
  "code": "session_not_started",
  "message": "session is not started",
  "device_id": "device_aabbccddeeff"
}
```

不新增 `recoverable`。`trace_id` 只在上行带入时回显。
设备可见 `message` 使用稳定短消息；`internal_error` 和 provider 原始异常细节不得透传给设备，详细信息只进入 Cloud 日志。

所有下行 `event / audio_chunk / error / disconnect` 都回显设备侧 `session_id / turn_id`；无法从当前消息或 active session 得到的字段才省略。

云端主动关闭连接前下发 `disconnect`，用于设备区分 idle timeout、连接替换和未来 fatal close：

```json
{
  "type": "disconnect",
  "reason": "idle_timeout",
  "device_id": "device_aabbccddeeff",
  "session_id": "sess_xxx"
}
```

## 5. factory 业务需求

app factory 负责对象组装：

```text
ASR/Agent/TTS clients
  -> VoicePipeline
  -> DeviceSession
  -> Gateway
```

规则：

1. provider client 可以复用。
2. 每个 `DeviceSession` 独立创建一个 `VoicePipeline`，避免 cancel 状态串扰。
3. app factory 不处理 WebSocket 协议。
4. app factory 不启动真实 WebSocket server。
5. app factory 不管理 provider 细节，不新增配置系统。

## 6. 后续可选

1. 设备认证。
2. CSV 或数据库保存已知 `device_id`，仅在真实需要设备记忆时再加。
3. 同一 `device_id` 多连接冲突策略细化。
4. 连接级限流和 IP 黑名单。
5. 更细粒度的播放完成确认和播放侧 ACK。
6. 下行音频流状态协议优化：当前 MVP 保持 `audio_chunk JSON + PCM binary`，每个 PCM binary 前都有自描述 JSON；如果后续 TTS 输出被切成大量小 chunk，JSON 频次成为设备侧解析和内存压力，可升级为 `audio_stream_start + binary* + audio_stream_end`：
   1. `VoicePipeline` 每次开始下发 wake/reply 音频前，先发送 `audio_stream_start`，携带 `session_id / turn_id / stream_id / kind / text / audio_format / sample_rate / channels / bits_per_sample`。
   2. `audio_stream_start` 后续连续 PCM binary frame 默认归属该 `stream_id`，不再要求每个 binary 前都附带 `audio_chunk` JSON。
   3. 结束时发送 `audio_stream_end`，携带 `session_id / turn_id / stream_id / total_bytes / duration_ms`。
   4. 设备侧必须维护 active audio stream；收到无 active stream 的 binary、stream_id 不匹配、session/turn 已失效时，必须丢弃并报协议错误或结束播放。
   5. `cancel / end / disconnect / new turn` 必须立即使当前 audio stream 失效，防止旧回复继续播放。
   6. 该优化属于下一步协议降噪和流式播放优化，不作为当前 MVP 阻塞项。
