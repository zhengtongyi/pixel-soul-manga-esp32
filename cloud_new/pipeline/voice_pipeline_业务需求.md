# VoicePipeline 业务需求

本文定义 `cloud_new/pipeline/voice_pipeline.py` 的业务职责。`VoicePipeline` 只编排 ASR、Agent stream、TTS 和音频归一化，不拥有设备连接。

```text
DeviceSession voice_worker
  -> VoicePipeline.transcribe_audio()
  -> pre_agent_router in app layer
  -> VoicePipeline.run_text_turn(send_chunk)
  -> send_chunk(PipelineAudioChunk)
```

## 1. 模块定位

VoicePipeline 是语音业务流水线。

负责：

1. 将 `AudioTurnInput` 转成 `AsrRequest` 并调用 ASR client。
2. 将普通用户文本转成 `AgentRequest` 并消费 Agent stream。
3. 按标点和长度限制切分 Agent delta。
4. 对每个短句调用 TTS client。
5. 将 TTS 输出归一化为设备可播放 PCM。
6. 生成 `PipelineAudioChunk` 并立即调用上层传入的 `send_chunk`。
7. 维护本轮 cancel 标记，收到取消后在检查点停止。

不负责：

1. 不读取或发送 WebSocket。
2. 不生成 JSON 协议。
3. 不创建 `session_id / turn_id / agent_session_key`。
4. 不调用 `pre_agent_router`。
5. 不管理设备连接生命周期。
6. 不创建 DeviceSession 级 worker。

## 2. ASR

`transcribe_audio(audio)` 只负责语音转文字。

规则：

1. 输入为 `AudioTurnInput`，音频 bytes 放在 `audio.audio`。
2. 上传元数据映射为 `AsrAudioMetadata`。
3. ASR 空文本抛 `PipelineError(code="audio_empty_transcript")`。
4. ASR busy 保留为 `asr_provider_busy`。
5. 其他 ASR 错误映射为 `asr_failed`。

## 3. Agent / TTS

`run_text_turn(..., send_chunk)` 负责普通文本回复。

规则：

1. 构造 `AgentRequest` 时必须传入 `device_id / session_id / turn_id / agent_session_key / trace_id`。
2. `agent_session_key` 只传给 Agent，不进入 `PipelineAudioChunk`。
3. Agent delta 按字符进入内部句子缓存。
4. 遇到 `。！？!?；;.` 且达到 `min_sentence_chars` 时触发 TTS。
5. 达到 `max_sentence_chars` 时强制触发 TTS。
6. Agent done 时 flush 剩余文本。
7. 没有任何可合成文本时抛 `PipelineError(code="agent_empty_reply")`。
8. TTS busy 保留为 `tts_provider_busy`，不合并、不重试。
9. TTS 输出必须归一化为 `pcm_s16le / 16000Hz / mono / 16-bit` 默认格式。

## 4. 冷启动问候

`run_wake_turn(..., send_chunk)` 复用 `run_text_turn()`。

规则：

1. 使用 `VoicePipelineConfig.warmup_user_text` 作为用户文本。
2. `kind` 固定为 `wake_greeting`。
3. 使用简短问候类 `agent_hint`。
4. 生成的 chunk 仍通过 `send_chunk` 下发。

## 5. send_chunk 契约

`send_chunk` 是 app 层传入的最小发送回调。

规则：

1. 参数只允许是 `PipelineAudioChunk`。
2. VoicePipeline 不知道回调内部是否发送 JSON、binary 或丢弃迟到 chunk。
3. DeviceSession 负责在 `send_chunk` 内检查连接和 turn 是否仍有效。
4. `send_chunk` 抛出的异常视为本轮 pipeline 失败。

## 6. 取消

取消是 best-effort。

规则：

1. DeviceSession 调用 `set_cancel_requested(True)`。
2. VoicePipeline 在 Agent stream、TTS 前后和发送前检查取消标记。
3. 已进入本地模型推理的 ASR/TTS 不强杀。
4. 取消后抛 `PipelineError(code="turn_cancelled")`。
5. 下一次 `run_text_turn()` 开始时重置 cancel 标记。

## 7. 测试要求

默认使用 fake ASR / Agent / TTS。

覆盖：

1. ASR request 构造和空文本。
2. Agent delta 逐句触发 TTS。
3. `min_sentence_chars / max_sentence_chars`。
4. done flush。
5. TTS busy / ASR busy 错误码保留。
6. normalize 错误。
7. wake greeting。
8. cancel_requested。
9. `agent_session_key` 不出现在 chunk。

真实 provider 可用性必须单独 smoke，不用 fake 结论替代。
