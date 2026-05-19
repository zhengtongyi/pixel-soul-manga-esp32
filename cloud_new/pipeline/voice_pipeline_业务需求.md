# VoicePipeline 业务需求

## 1. 定位

`VoicePipeline` 只编排 ASR、Agent stream、TTS 和音频归一化，生成可下发设备的 `PipelineAudioChunk`。

它不拥有：

- WebSocket 连接。
- 设备 JSON 协议。
- `session_id / turn_id / agent_session_key` 生成。
- `pre_agent_router`。
- timeout/watchdog。
- session cleanup。

主链路：

```text
DeviceSession voice_worker
  -> VoicePipeline.transcribe_audio(audio)
  -> pre_agent_router in app layer
  -> VoicePipeline.run_text_turn(..., send_chunk)
  -> send_chunk(PipelineAudioChunk)
```

## 2. ASR

`transcribe_audio(audio)` 负责语音转文字。

规则：

- 输入为 `AudioTurnInput`。
- 使用 `audio.upload` 构造 `AsrAudioMetadata`。
- ASR 空文本抛 `PipelineError(code="audio_empty_transcript")`。
- 咳嗽、语气声、单字符异常等噪声文本抛 `PipelineError(code="audio_noise_transcript")`。
- ASR busy 保留 `asr_provider_busy`。
- 其他 ASR 错误映射为 `asr_failed`。

## 3. Agent / TTS

`run_text_turn(..., send_chunk)` 负责普通文本回复。

规则：

- `AgentRequest` 必须携带 `device_id / session_id / turn_id / agent_session_key / trace_id`。
- `agent_session_key` 只传给 Agent，不进入 `PipelineAudioChunk`。
- Agent delta 按标点切句。
- 只按常见标点触发 TTS；不再按长度强制切句。
- Agent done 时 flush 剩余文本。
- 没有任何可合成文本时抛 `agent_empty_reply`。
- TTS busy 保留 `tts_provider_busy`。
- TTS 输出归一化为设备可播 PCM。
- 每个 `PipelineAudioChunk` 生成后立即调用 `send_chunk`。

当前 Agent 输出约束：

```text
请用自然口语回答。
只使用常见标点符号断句。
每句10到20个汉字。
仅使用3500常用汉字和常见标点。
不要输出表情符号、英文、数字和生僻字。
```

## 4. wake greeting

`run_wake_turn(..., send_chunk)` 复用 `run_text_turn()`：

- `user_text` 使用 `VoicePipelineConfig.warmup_user_text`。
- `kind` 固定为 `wake_greeting`。
- `agent_hint` 要求简短问候。

## 5. send_chunk 契约

`send_chunk` 是 app 层传入的最小发送回调。

规则：

- 参数只允许是 `PipelineAudioChunk`。
- VoicePipeline 不知道回调内部是否发送 JSON/binary。
- DeviceSession 在 `send_chunk` 中检查 session/turn 是否仍有效。
- `send_chunk` 抛异常时，本轮 pipeline 失败。

## 6. cancel

取消是 best-effort：

- DeviceSession 调用 `set_cancel_requested(True)`。
- VoicePipeline 在 Agent stream、TTS 前后、send 前检查取消标志。
- 已进入本地 provider 推理的请求不强杀。
- 取消后抛 `PipelineError(code="turn_cancelled")`。
- 下一次 `run_text_turn()` 开始时重置 cancel 标志。

## 7. timeout 归属

VoicePipeline 不再提供 `progress_cb`，也不维护 turn progress watchdog。

当前 timeout 归属：

- 设备侧 `AIService`：45 秒没有真实 cloud 下行 frame，发送 `end(reason="device_recv_watchdog_timeout")` 并收口会话。
- cloud_new `DeviceSession`：60 秒没有设备上行 JSON 时 `disconnect(reason="idle_timeout")`。

这样可以避免 pipeline、app、设备三处同时维护 timeout，导致状态互相清理。

## 8. 测试要求

默认使用 fake ASR / Agent / TTS。

必须覆盖：

- ASR request 构造。
- 空 transcript。
- 噪声 transcript。
- 控制词不被噪声过滤误杀。
- Agent delta 按标点切句。
- done flush。
- unsupported display char 丢弃。
- TTS busy / ASR busy 错误码保留。
- normalize 失败。
- wake greeting。
- cancel_requested。
- `agent_session_key` 不出现在 chunk。

真实 provider 可用性必须单独 smoke，不用 fake 结果替代。
