# Session 模块说明

## 1. 模块定位

`Session` 是设备侧 AI Session owner。它负责维护云端协议里的 session / turn 上下文，并用一套业务状态描述本地会话阶段。

Stop reason 当前口径：

- `session_stop()` 保持默认语义：active session 下发送 `session_close(reason="client_request")`。
- `session_stop_with_reason(reason)` 允许调用方指定 close reason，并使用同一个值作为 `trace_id`。
- AppApplication 的 BOOT 长按主动退出调用 `session_stop_with_reason("user_exit")`。

核心链路：

```text
SRService -> audio_tx_ringbuf -> WebSocketTask -> cloud
cloud -> WebSocketTask -> audio_rx_ringbuf -> tts_player/AudioService
```

Session 不逐帧搬运、筛选或修改 PCM；它只决定：

```text
session / turn 上下文
协议消息收发
上行 audio_publish 授权时机
下行播放上下文清理
本地播放完成后何时回 LISTENING
```

一句话边界：

```text
Protocol 管消息格式；WebSocketTask 管 WebSocket IO 和 ringbuf 搬运；SRService 管 wake、人声检测和授权后的上行 PCM 发布；tts_player 管下行 PCM sink；Session 管业务状态、session/turn 上下文和管道开关时机。
```

## 2. 文件边界

```text
components/service/include/session.h
components/service/src/session/session.c
components/service/src/session/session_internal.h
components/service/src/session/session_adapters.c
components/service/src/session/test/
```

`session_internal.h` 是私有 adapter 边界，不进入 public API。默认真实 adapter 负责 WebSocketTask 生命周期、TTSPlayer 生命周期，并把 `session_set_audio_publish_enabled()` 接到 `sr_service_set_audio_publish_enabled()`，把 `session_publish_voice_prefix()` 接到 `sr_service_publish_voice_prefix()`。

## 3. Public API

```c
esp_err_t session_start(const session_config_t *config);
esp_err_t session_stop(void);
esp_err_t session_stop_with_reason(const char *reason);
esp_err_t session_set_audio_publish_enabled(bool enabled);
esp_err_t session_publish_voice_prefix(void);
esp_err_t session_set_output_ducking(bool enabled);
esp_err_t session_terminate_turn(const char *reason);
esp_err_t session_poll_output_state(void);
session_snapshot_t session_get_snapshot(void);
```

`session_snapshot_t.streaming_enabled` 是历史 smoke runner 的兼容别名，当前语义等同于 `audio_publish_enabled`。新代码应优先使用 `audio_publish_enabled`。
`session_snapshot_t.voice_input_ready` 表示正式用户输入窗口已经打开；`wake_start` 到首个 `output_text` 之前必须为 false，避免 wake greeting 前的残音被上传。

## 4. 单一业务状态模型

```c
typedef enum {
    SESSION_STATE_IDLE = 0,
    SESSION_STATE_LISTENING,
    SESSION_STATE_THINKING,
    SESSION_STATE_SPEAKING,
    SESSION_STATE_ERROR,
} session_state_t;
```

### IDLE

没有 active session。初始状态、stop、server close、timeout、本地收口后都回到 `IDLE`。

### LISTENING

Session 已建立，`wake_start` 已发送，等待用户输入或等待本地播放完成后的下一轮输入。

关键约束：

```text
session_start_ack -> wake_start 之后，到首个 wake greeting output_text 之前，audio_publish_enabled=false
wake_start -> 首个 output_text 之前，voice_input_ready=false，任何 publish enable 都应失败
wake greeting 播放完成并回 LISTENING 后，audio_publish_enabled 仍为 false
Voice Activity START 后由 App/SessionController 显式打开 audio_publish_enabled
```

### THINKING

收到带 ASR 文本的 `turn_new` 后进入。`input_text` 保存用户 ASR 文本，供 UI 显示 `THINKING: <ASR文本>`。

空文本 wake greeting `turn_new` 不显示 THINKING，保持 LISTENING，直到 `output_text` 到达后进入 SPEAKING。

### SPEAKING

收到当前 turn 的 `output_text` 后进入。SPEAKING 跟随本地播放状态，不直接跟随云端 `turn_done`。

当前策略：

```text
output_text:
  state = SPEAKING
  audio_publish_enabled=false

turn_done:
  output_pending_done=true
  不立即回 LISTENING

本地播放 drained:
  output_context_active=false
  state = LISTENING
  audio_publish_enabled=false
```

当前设备策略：AppSessionController 在 `SPEAKING` 期间关闭 SR Voice Activity。播放期自动 VAD barge-in 不是主路径；`KEY` 单击执行 `turn_terminate`，设备本地立即停播并回到 `LISTENING` 后再采集下一句用户语音。

### ERROR

协议 parse、消息语义、send、adapter 或非 `server_busy` 错误进入 ERROR。ERROR 路径会清下行、关闭 audio publish，并通知 App 层收口。

## 5. 协议主线

```text
session_start()
  -> start WebSocketTask / queues / TTSPlayer
  -> send session_start

session_start_ack(accepted=true)
  -> send wake_start(cold_start_warmup=true)
  -> state = LISTENING
  -> audio_publish_enabled=false

turn_new(text non-empty)
  -> active_turn_id = turn_id
  -> input_text = text
  -> clear old downlink if replacing an active output context
  -> state = THINKING

turn_new(text empty)
  -> active_turn_id = turn_id
  -> state = LISTENING

output_text(current turn)
  -> output_text = assistant text
  -> state = SPEAKING
  -> audio_publish_enabled=false

turn_done(current turn)
  -> output_pending_done=true
  -> wait local playback drained

session_close(current session)
  -> close local pipeline
  -> reset snapshot to IDLE
```

`turn_new` 是强边界；新 turn 替换旧 turn 时清下行 PCM 和旧输出上下文，但不关闭整个 session。

### Turn terminate

`session_terminate_turn(reason)` 是设备侧 turn 终止接口，当前由 `KEY` 单击触发。它会发送 `turn_terminate` 通知云端取消当前 turn，同时立即停止当前本地 TTS 输出并回到 `LISTENING`；本地停播不等待 ACK。

行为约束：

```text
precondition:
  session_active=true
  state=SPEAKING
  output_context_active=true

effect:
  send turn_terminate(session_id, active_turn_id, reason)
  clear local downlink PCM
  disable rx audio gate until old turn_done or next turn_new
  remember terminated active_turn_id
  output_context_active=false
  output_pending_done=false
  output_playback_active=false
  audio_publish_enabled=false
  streaming_enabled=false
  state=LISTENING

late old turn:
  output_text(terminated turn) -> ignore
  turn_done(terminated turn) -> ignore
  turn_terminate_ack(terminated turn) -> accept/ignore without changing UI state
```

`turn_terminate_ack.accepted=true` 只表示云端已接收并使当前 turn 失效；`accepted=false` 不恢复本地旧输出。BOOT 长按退出整个 AI Session，仍使用 `session_stop_with_reason("user_exit")` 和 `session_close(reason="user_exit")`，不等同于 turn terminate。

## 6. 音频管道控制原则

### 上行

```text
SRService 实际写 audio_tx_ringbuf。
WebSocketTask 读取 audio_tx_ringbuf 并发送 binary PCM。
Session 只控制 audio_publish_enabled，并提供显式 voice prefix 发布入口。
```

默认时机：

```text
BOOT 激活 / WakeNet 前:
  audio_publish_enabled=false

session_start_ack -> wake_start -> wake greeting output_text 前:
  audio_publish_enabled=false

LISTENING 正式输入:
  Voice Activity START 后先发布 voice prefix，再临时打开 audio_publish_enabled

SPEAKING:
  audio_publish_enabled=false
  voice_activity_enabled=false
  KEY 单击发送 turn_terminate，本地立即停播后回 LISTENING

close / stop / timeout / error:
  audio_publish_enabled=false
```

### 下行

```text
WebSocketTask 写 audio_rx_ringbuf。
tts_player 消费 audio_rx_ringbuf 并播放。
Session 只在 turn replacement、close、stop、error 时清下行。
```

`session_poll_output_state()` 读取 TTSPlayer snapshot，用本地 `playback_active/backlog_ms` 决定 `SPEAKING -> LISTENING` 的时机。

## 7. 当前 TDD 覆盖

核心 host/static 覆盖：

```text
test_02_start_to_listening.py
test_03_wake_start_before_streaming.py
test_04_turn_new_to_thinking.py
test_05_output_text_to_speaking.py
test_06_turn_replacement_clears_downlink.py
test_07_timeout_closes_pipeline.py
test_10_real_adapter_streaming_after_wake.py
test_18_turn_done_returns_to_listening.py
test_23_output_ducking_static.py
test_24_empty_wake_turn_stays_listening.py
test_25_backlog_poll_callback_static.py
```

运行方式：

```powershell
Get-ChildItem components\service\src\session\test -Filter test_*.py |
  Sort-Object Name |
  ForEach-Object { python $_.FullName }
```

## 8. 设计约束

- SR `voice_activity_enabled` is controlled by AppSessionController from Session snapshots.
- It is enabled only for formal `LISTENING && voice_input_ready` input windows.
- It is disabled during wake greeting, `THINKING`, `SPEAKING`, close/error/user exit and turn terminate.

- `IDLE / LISTENING / THINKING / SPEAKING / ERROR` 是唯一业务状态模型。
- `audio_publish_enabled` 是 Session 对 SR 的上行授权；不是 SR 运行态，也不是 VAD 状态。
- `session_publish_voice_prefix()` 只用于显式补 `vad_cache/pre-roll`，调用方必须自己决定时机。
- `streaming_enabled` 只作为兼容字段保留。
- `wake_start` 发送成功到首个 `output_text` 前不允许上传 binary input audio。
- `SPEAKING` 默认关闭上行和 Voice Activity；播放期打断主路径是 KEY 触发 `turn_terminate`。
- `turn_done` 不直接关闭 session，也不直接结束 SPEAKING；必须等本地播放 drained。
- Session 不理解 stop 文本语义，不做 ASR endpoint；这些仍由云端和上层策略处理。
