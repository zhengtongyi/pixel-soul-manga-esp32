# DeviceSession 业务需求

本文定义 `cloud_new/app/device_session.py` 的业务职责。Gateway 校验第一条 `connect` 后，`DeviceSession` 拥有该设备 WebSocket 连接，并负责后续设备业务消息。

```text
DeviceSession owns websocket
  -> confirms connect
  -> receives hello/audio/end
  -> voice_worker
  -> VoicePipeline
  -> sends JSON/binary to device
```

## 1. 模块定位

DeviceSession 是单设备连接 owner。

负责：

1. 持有 `device_id / active_session_id / agent_session_key / current_turn_id`。
2. 创建时绑定 `DeviceAudioConfig`，MVP 不提供 `set_audio_config()`。
3. 发送 `connect_ack`。
4. 接收并处理 `hello / audio / end`。
5. 调用 `VoicePipeline.transcribe_audio()`、`run_text_turn()`、`run_wake_turn()`。
6. 生成数据后直接通过 WebSocket transport 异步发送 JSON 和 binary。
7. 保证任何下行内容不包含 `agent_session_key`。
8. 持有一个常驻 `voice_worker`，wake/audio 都交给 worker 串行执行。

不负责：

1. 不 accept WebSocket。
2. 不校验设备认证。
3. 不保存跨进程设备记忆。
4. 不直接调用 provider client，必须通过 `VoicePipeline`。
5. 不保存聊天历史或长期记忆。

## 2. connect

`connect` 表示设备尝试建立本次 Cloud 连接。它不是注册，不创建 active session，也不触发冷启动问候。

Gateway 已完成的事情：

1. 读取 WebSocket 第一条 JSON。
2. 校验 `type == "connect"`。
3. 校验 `device_id` 和 `audio_config`。
4. 创建或复用当前进程内的 `DeviceSession`。
5. 将 `connect_payload` 交给 `DeviceSession.run(connect_payload)`。

DeviceSession 必须完成的事情：

1. 确认 `connect_payload.device_id` 与当前 `device_id` 一致。
2. 发送 `connect_ack`，回显本次生效的 `audio_config`。
3. 不生成 `active_session_id / agent_session_key / turn_id`。
4. 不持久化设备信息。
5. 不读取或修改长期配置。

```json
{
  "type": "connect_ack",
  "device_id": "device_aabbccddeeff",
  "accepted": true,
  "audio_config": {
    "input_audio_format": "pcm_s16le",
    "output_audio_format": "pcm_s16le",
    "sample_rate": 16000,
    "channels": 1,
    "bits_per_sample": 16
  }
}
```

`connect` 失败只关闭本次 WebSocket 连接，不影响其他设备连接。

## 3. hello

`hello` 表示设备进入 AI Footer。

规则：

1. 首次有效 `hello` 创建 active session。
2. 派生 Cloud 内部 `agent_session_key`，只传给 Agent，不下发设备。
3. 默认触发冷启动问候，生成 `wake_greeting` 音频。
4. 已 active 时重复 `hello` 只返回 `hello_ack(started=false)`。

## 4. audio

`audio` 使用两帧上行：先 JSON metadata，再紧随 binary audio。

```json
{
  "type": "audio",
  "audio_format": "pcm_s16le",
  "sample_rate": 16000,
  "channels": 1,
  "bits_per_sample": 16,
  "actual_bytes": 32000,
  "duration_ms": 1000
}
```

规则：

1. 未 `hello` 时返回 `session_not_started`。
2. voice worker 正忙或已有 pending job 时返回 `voice_pipeline_busy`。
3. `actual_bytes` 与 binary 长度不一致时返回 `invalid_audio_metadata`。
4. `audio_format / sample_rate / channels / bits_per_sample` 必须匹配 `DeviceAudioConfig`，否则返回 `invalid_audio_metadata`。
5. ASR 空文本、provider busy、Agent/TTS 错误转成 error JSON。
6. `tts_provider_busy` 直接结束本轮 turn，由外部决定是否重试。
7. `recv_loop` 不等待 audio turn 完成，收到 audio 后只投递给 `voice_worker`。

## 5. 打断 / cancel

打断的目标是尽快停止当前 turn 的后续下行，清理 session 状态，把连接控制权还给设备或关闭连接。它不是强杀底层模型推理。

触发来源：

1. 设备发送 `end`。
2. WebSocket 断开。
3. 空闲超时。
4. 后续可选新增 `cancel` 消息，用于只取消当前 turn、不结束 active session。

MVP 语义：

1. `end / disconnect / idle timeout` 结束 active session。
2. 如当前 turn 正在执行，调用 `VoicePipeline.set_cancel_requested(True)` 并取消 `voice_worker` task；取消路径由 DeviceSession 收口，不向设备暴露内部 `CancelledError`。
3. 排队中的 ASR/TTS provider job 如果支持取消，应跳过或取消。
4. 已进入本地模型推理的 ASR/TTS 不强杀，避免破坏 provider 内部状态。
5. turn 已被取消后，DeviceSession 不得继续发送该 turn 的 `audio_chunk`。
6. 如果 WebSocket 仍可用，下发 `session_ended`；断连时只做本地清理。

实现边界：

1. DeviceSession 内部固定为 `recv_loop + voice_worker`：`recv_loop` 持续收消息，`voice_worker` 串行执行语音 job。
2. `voice_worker` 随 DeviceSession 创建，只创建一次，不为每条 audio 重复创建 task。
3. Gateway 不参与 turn cancel，不缓存下行，不重新路由设备消息。

## 6. end / disconnect

`end` 清理当前 active session。WebSocket 断开时 `run()` 也做 best-effort cleanup。

规则：

1. 清空 `active_session_id / agent_session_key / current_turn_id`。
2. 如当前 turn 正在执行，只做 best-effort cancel 标记。
3. 发送 `session_ended` event。
4. 关闭 transport。

## 7. 下行消息

### event

MVP event：

- `session_started`
- `session_ended`
- `device_control`

### audio_chunk

音频下行固定为 JSON metadata 后紧跟 PCM binary：

```json
{
  "type": "audio_chunk",
  "kind": "reply",
  "audio_format": "pcm_s16le",
  "sample_rate": 16000,
  "channels": 1,
  "bits_per_sample": 16,
  "bytes_len": 3200
}
```

### error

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

## 8. 空闲超时

空闲超时归 `DeviceSession.run()` 管理。

```text
等待下一条设备消息超时
  -> best-effort end active session
  -> close websocket
  -> run() 返回
```

pipeline 正在执行时不承诺强实时取消 provider 请求；后续如需要播放中打断，再单独设计。
