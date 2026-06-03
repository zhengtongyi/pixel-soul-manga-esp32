# SRService 模块说明

## 1. 一句话定位

`SRService` 是 Session 的设备侧语音输入执行器：负责听人声、辨别人声，并在 Session 授权时发布 AFE 后单通道 PCM。

SRService 不创建 AI Session，不理解 turn，不发送 WebSocket 帧，不控制 TTS 播放，也不处理 UI/BOOT 产品语义。它只暴露少量 public interface，让 Session 决定什么时候激活、什么时候检测 Voice Activity、什么时候允许发布音频。

当前主链路：

```text
AudioService input
  -> sr_feed_task
  -> ESP-SR AFE
  -> sr_detect_task
  -> Wake Detect
  -> Voice Detect
  -> Audio Publish when authorized
  -> shared audio_tx_ringbuf
```

## 2. 文件边界

```text
components/service/include/sr_service.h
components/service/src/sr/sr_service.c
components/service/src/sr/test/
```

| 文件 | 职责 |
| --- | --- |
| `sr_service.h` | 唯一 public interface：配置、运行诊断态、事件、snapshot、voice activity 开关、audio publish 授权和 voice prefix 发布。 |
| `sr_service.c` | 完整 implementation：feed/detect task、WakeNet、VAD/RMS、pre-roll、vad_cache、授权后的 ringbuf 写入、低层诊断日志。 |
| `test/` | SR 模块测试计划、静态检查和设备侧 smoke runner。 |

## 3. Public API

### `sr_service_set_active(bool active)`

运行门控，只表示 SR 是否工作：

```text
active=false:
  state -> PAUSED
  feed/detect task 等待 notify
  清 wake_latched、voice activity、audio publish、pre-roll/vad_cache 上下文

active=true:
  state -> RUNNING
  下一轮 detect 前 reset AFE buffer
  等待 WakeNet
```

### `sr_service_set_voice_activity_enabled(bool enabled)`

Voice Activity detect gate. It is not the same as `sr_service_set_active()`.

```text
enabled=false:
  WakeNet/feed/detect task remain available
  skip VAD/RMS voice activity events after wake_latched
  close audio_publish_enabled
  clear active voice candidate/cache state

enabled=true:
  after wake_latched, run VAD/RMS and emit VOICE_ACTIVITY_START / END
  Audio Publish is still separately controlled by audio_publish_enabled
```

### `sr_service_set_audio_publish_enabled(bool enabled)`

音频发布授权，不等于“连续上传所有 PCM”。

```text
enabled=false:
  SR 仍可检测 WakeNet
  当 voice_activity_enabled=true 时仍可检测 Voice Activity
  不写 audio_tx_ringbuf

enabled=true:
  仅当 wake_latched && audio_publish_enabled 时写 audio_tx_ringbuf
  不再额外检查 voice_activity_active
  写入当前 AFE mono PCM，由 Session 决定何时打开和关闭授权
```

### `sr_service_publish_voice_prefix()`

显式发布前置补偿，只负责把当前缓存的 `vad_cache` 和最多 200ms `pre-roll` 写入 `audio_tx_ringbuf`。

```text
不判断 wake_latched
不判断 audio_publish_enabled
不改变 SR 状态
由 Session 在打开用户人声上行前主动调用
```

### `sr_service_reset_wake()`

清除本轮 wake latch、Voice Activity 和发布上下文。用于 session close、user exit、start failed、SR deactivate 等收口路径。

## 4. 运行诊断态

```c
typedef enum {
    SR_SERVICE_STATE_DISABLED = 0,
    SR_SERVICE_STATE_RUNNING,
    SR_SERVICE_STATE_PAUSED,
    SR_SERVICE_STATE_ERROR,
} sr_service_state_t;
```

这些状态只描述 SR 模块运行情况，不表达 AI 业务态。AI 的 `IDLE / LISTENING / THINKING / SPEAKING` 由 Session/App 层负责。

## 5. 事件语义

| 事件 | 含义 |
| --- | --- |
| `SR_SERVICE_EVENT_WAKE_WORD` | WakeNet 命中，已 latch，本轮只发一次。 |
| `SR_SERVICE_EVENT_VOICE_ACTIVITY_START` | 唤醒后 ESP-SR VAD 命中，或 RMS fallback 连续满足 200ms。 |
| `SR_SERVICE_EVENT_VOICE_ACTIVITY_END` | voice candidate 不再满足条件，人声段结束。 |
| `SR_SERVICE_EVENT_ERROR` | input、AFE、任务或资源出现 fatal 错误。 |

事件只表示 SR 观察到的事实。是否启动 session 由 App 编排；是否打开 Voice Activity、是否允许上传，由 Session 决策。

## 6. Detect 三段式

### Wake Detect

```text
if !wake_latched:
  只检测 WakeNet
  命中后 wake_latched=true
  发 SR_SERVICE_EVENT_WAKE_WORD
  跳过或继续后续流程由当前 fetch result 的数据决定，但写 ringbuf 仍需要 audio_publish_enabled
```

Wake 事件有去重：`wake_latched=true` 后不会重复发 wake。

### Voice Detect

```text
if wake_latched:
  读取 AFE 后 mono PCM
  更新 RMS/peak 和 RMS EMA 诊断值
  ESP-SR VAD 是主判断；VAD 漏判时，使用 400ms RMS EMA 作为 voice_active fallback
  发 VOICE_ACTIVITY_START / END 边沿事件
  缓存 vad_cache 和 pre-roll，供显式 prefix publish 使用
```

当前 VAD 配置：

```text
VAD_MODE_0
vad_min_speech_ms = 100
vad_min_noise_ms = 800
voice start = 0ms
voice end = 800ms
```

RMS/peak 仍作为诊断观测值；`rms_gate_ema` 是独立的 400ms 加权均值，只在 VAD 漏判时参与 `VOICE_ACTIVITY_START / END` fallback。VAD 命中仍立即触发，RMS fallback 需要连续满足 200ms，避免短促噪音直接开启上行。Session 只根据 SR 发出的 Voice Activity event 决定何时发布 prefix、何时打开或关闭 `audio_publish_enabled`。

RMS fallback 当前固定参数：

```text
window_ms = 400
alpha ~= 1 - exp(-32 / 400) ~= 0.08
input_cap = 32
threshold = 8
start_confirm_ms = 200
storage = Q8 fixed-point
```

### Audio Publish

```text
if wake_latched && audio_publish_enabled:
  写当前 AFE mono PCM

每帧都会维护 pre-roll 缓存
是否打开/关闭 audio_publish_enabled 由 Session 决策
```

`audio_tx_ringbuf` 满时整帧丢弃并限频日志，不阻塞 detect task。

## 7. Session 职责

```text
BOOT 激活 SR:
  sr_service_set_active(true)
  audio_publish_enabled=false

WakeNet 命中:
  App 请求 Session start
  session_start_ack 后发送 wake_start
  首个 output_text 前仍保持 audio_publish_enabled=false

非播放期正式输入:
  SR 发 Voice Activity START 后，Session 先清 audio_tx_ringbuf 并打开 audio_publish_enabled=true
  然后调用 sr_service_publish_voice_prefix()

SPEAKING:
  voice_activity_enabled=false by default
  TTS playback does not produce Voice Activity events by default
  KEY single click is the primary turn_terminate path
  audio_publish_enabled=false

session_close / user_exit / start_failed / SR deactivate:
  关闭 audio_publish_enabled
  清 wake_latched、Voice Activity、pre-roll/vad_cache 上下文

KEY turn terminate:
  audio_publish_enabled=false
  Session 关闭上行授权时清 audio_tx_ringbuf
  清 audio_tx_ringbuf 不清 pre-roll/vad_cache；完整 reset_wake 才清语音上下文
  下一轮用户语音仍由 VOICE_ACTIVITY_START 决定何时显式发布 prefix 并打开上行授权
```

## 8. 维护约束

- `Audio Publish` 只看 `wake_latched && audio_publish_enabled`，不要再把 VAD、post-roll 或 voice_active 条件塞回发布路径。
- `vad_cache/pre-roll` 通过 `sr_service_publish_voice_prefix()` 显式发布，接口只负责写缓存，不做业务状态判断。
- 不让 Session 逐帧消费 PCM；Session 只切换授权，并在合适时机调用 prefix publish。
- 不把 stop intent、end_session、device_action 放进 SR；SR 不理解文本语义。
- SPEAKING 默认关闭 Voice Activity；播放期打断主路径是 KEY 触发 `turn_terminate`。
