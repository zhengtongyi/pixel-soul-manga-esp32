# VoicePipeline 设计开发说明

## 1. 文件边界

```text
cloud_new/pipeline/voice_pipeline.py
cloud_new/pipeline/types.py
cloud_new/pipeline/pre_agent_router.py
```

`voice_pipeline.py` 只做 ASR -> Agent -> TTS -> PCM chunk 编排。

## 2. 公开类型

```python
@dataclass(frozen=True)
class VoicePipelineConfig:
    target_audio_format: str = "pcm_s16le"
    target_sample_rate: int = 16000
    target_channels: int = 1
    target_gain_db: int = 0
    min_sentence_chars: int = 10
    max_sentence_chars: int = 20
    warmup_user_text: str = "用户已唤醒，请给一句简短问候。"

@dataclass(frozen=True)
class PipelineAudioChunk:
    kind: str
    text: str
    chunk_index: int
    pcm_bytes: bytes
    audio_format: str
    sample_rate: int
    channels: int
    bits_per_sample: int
    duration_ms: int | None = None
```

`min_sentence_chars / max_sentence_chars` 当前主要用于 prompt 约束和测试配置；实际 TTS 触发只按标点和 done flush。

## 3. API

```python
async def transcribe_audio(audio: AudioTurnInput) -> str
```

```python
async def run_text_turn(
    *,
    device_id: str,
    session_id: str,
    agent_session_key: str,
    user_text: str,
    kind: str,
    send_chunk: ChunkSender,
    turn_id: str | None = None,
    trace_id: str | None = None,
    agent_hint: str | None = None,
) -> None
```

```python
async def run_wake_turn(
    *,
    device_id: str,
    session_id: str,
    agent_session_key: str,
    trace_id: str | None = None,
    send_chunk: ChunkSender,
) -> None
```

注意：当前已经移除 `progress_cb`，timeout 不在 VoicePipeline 内处理。

## 4. ASR 实现

阶段：

1. 根据 `AudioTurnInput.upload` 构造 `AsrRequest`。
2. 调用 `asr_client.transcribe()`。
3. trim transcript。
4. 空文本抛 `audio_empty_transcript`。
5. 噪声文本抛 `audio_noise_transcript`。
6. 返回有效 transcript。

噪声文本规则：

- 去掉常见标点和空白后为空：不作为噪声，由空文本逻辑处理。
- `Ah. / uh / um / hmm` 等英文语气词视为噪声。
- 单个 ASCII 字母视为噪声。
- 全部由 `嗯啊呃哦喔唔咳哈哼` 等填充音组成时视为噪声。

## 5. Agent/TTS 实现

阶段：

1. 构造 `AgentRequest`，带上短句输出约束。
2. 消费 `agent_client.stream()`。
3. delta 到来时追加到句子 buffer。
4. 遇到常见标点时 flush 句子。
5. 每个句子调用 TTS。
6. TTS 输出通过 `normalize_tts_audio()` 转成设备 PCM。
7. 构造 `PipelineAudioChunk`。
8. 调用 `send_chunk(chunk)`。
9. Agent done 时 flush 剩余文本。

字符过滤：

- 只保留 `_SENTENCE_CHARS` 中的常见汉字。
- 标点只作为切句边界，不进入 TTS 文本。
- 表情符号、生僻字、英文、数字默认丢弃。

## 6. wake turn

`run_wake_turn()` 调用 `run_text_turn()`：

```text
user_text = config.warmup_user_text
kind = "wake_greeting"
agent_hint = "用户刚刚唤醒设备，请用一句简短问候回应。"
```

## 7. cancel

`set_cancel_requested(True)` 只设置本轮取消标志。

检查点：

- Agent stream 每次事件后。
- 每个句子 TTS 前。
- TTS 完成后。
- `send_chunk` 前。

取消时抛：

```text
PipelineError(code="turn_cancelled")
```

## 8. 错误映射

| 来源 | PipelineError code |
| --- | --- |
| ASR empty transcript | `audio_empty_transcript` |
| ASR noise transcript | `audio_noise_transcript` |
| ASR busy | `asr_provider_busy` |
| 其他 ASR error | `asr_failed` |
| Agent error | `agent_failed` |
| Agent empty reply | `agent_empty_reply` |
| TTS busy | `tts_provider_busy` |
| 其他 TTS error | `tts_failed` |
| normalize error | `audio_normalize_failed` |
| cancel | `turn_cancelled` |

## 9. 测试边界

pipeline 单测只验证编排行为，不验证设备 WebSocket：

- `transcribe_audio()` request 和错误。
- `run_text_turn()` chunk 生成。
- prompt hint。
- 标点切句和 done flush。
- 非显示字符丢弃。
- provider error 映射。
- wake greeting。
- cancel。

`turn_progress_timeout` 相关测试已经移除，因为当前 timeout 由设备侧 `AIService` recv watchdog 和 app 层 idle timeout 负责。
