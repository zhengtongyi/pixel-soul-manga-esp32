# SRService 模块说明

## 1. 模块定位

`SRService` 是独立的语音前端事件源。它封装 `AudioService` 输入、ESP-SR AFE、WakeNet、VAD、speech PCM buffer 和流式 PCM ringbuf，但不理解 AI 会话、cloud 协议、UI、播放状态或 BOOT 产品语义。

当前链路：

```text
AudioService input
  -> SRService feed task
  -> ESP-SR AFE
  -> SRService detect task
  -> WAKE_WORD / SPEECH_START / SPEECH_END / TIMEOUT / ERROR
  -> AFE mono PCM 写入 stream ringbuf
  -> AIService TX worker 读取 ringbuf 并上传到 cloud
```

SRService 负责：

- 打开受控的 `AudioService` 麦克风输入。
- 初始化 ESP-SR model、AFE、WakeNet、VAD。
- 按单一 active 门控挂起或恢复 feed/detect task。
- 产出 wake/VAD 诊断事件。
- 管理最近一次 speech_end PCM buffer 和 pre-roll。
- 管理流式 ASR 上行使用的 AFE mono PCM ringbuf。
- 维护 `sr_service_snapshot_t` 供诊断读取。

SRService 不负责：

- 不连接 cloud，不生成 `session_id / turn_id / stream_id`。
- 不调用 `AIService`，也不包含 `ai_service.h`。
- 不处理播放状态，不做 playback guard。
- 不操作 UI，不决定 BOOT/KEY 行为。
- 不判断某段 speech 是否应该上传；当前业务上传由 AIService 从 ringbuf 连续读取。

## 2. 文件边界

```text
components/service/include/sr_service.h
components/service/src/sr/sr_service.c
components/service/src/sr/sr_service_helpers.c
components/service/src/sr/sr_service_internal.h
```

| 文件 | 职责 |
| --- | --- |
| `sr_service.h` | 对外 API、状态、事件、配置和 snapshot。 |
| `sr_service.c` | public API、ESP-SR backend、feed/detect task、Wake/VAD 状态机。 |
| `sr_service_helpers.c` | 私有辅助：时间换算、buffer/ringbuf、pre-roll、音量统计、AudioService 输入封装。 |
| `sr_service_internal.h` | `src/sr` 内部共享结构和 helper 原型，不属于 public API。 |

公共边界只有 `components/service/include/sr_service.h`。`sr_service_internal.h` 不加入 public include，也不被 App 或 AIService 直接包含。

## 3. Public API

### `sr_service_start()`

```c
esp_err_t sr_service_start(const sr_service_config_t *config,
                           sr_service_event_cb_t cb,
                           void *cb_ctx);
```

启动 SRService，打开 `AudioService` 输入，初始化 ESP-SR backend，并创建 feed/detect task。`cb` 是唯一事件输出口，回调内必须轻量，不能做网络、播放或长耗时逻辑。

### `sr_service_set_active()`

```c
esp_err_t sr_service_set_active(bool active);
```

唯一运行门控。产品主链路里，BOOT 长按进入/退出 AI 模式只切 `active`，不反复 start/stop SR。

```text
active=false:
  feed/detect task 挂起等待 notify
  清理 speech_active、pending speech audio、wake suppress、stream ringbuf
  不释放模型、AFE、AudioService 输入

active=true:
  通知 feed/detect task 恢复
  必要时 reset AFE buffer
  正常产出 Wake/VAD 事件和 stream ringbuf PCM
```

### `sr_service_stream_read()`

```c
esp_err_t sr_service_stream_read(void *dst, size_t dst_size, size_t *out_size);
```

读取 AFE fetch 后的 mono PCM，用于流式 ASR 上行。格式固定为：

```text
pcm_s16le / 16000Hz / mono / 16-bit
```

ringbuf 满时丢旧帧并记录 overrun。这个取舍优先保证低延迟：宁可丢掉旧音频，也不把延迟无限堆到 cloud。

### `sr_service_take_speech_end_audio()`

```c
esp_err_t sr_service_take_speech_end_audio(uint8_t **data,
                                           size_t *size,
                                           uint32_t *duration_ms);
```

读取最近一次 VAD 分段结束后的 speech PCM。当前流式 ASR 主路径不依赖它上传业务音频，但仍保留给诊断、host test 和 one-shot 回滚路径。调用方取得 buffer 后必须用 `sr_service_release_speech_audio()` 释放。

### `sr_service_get_snapshot()`

```c
sr_service_snapshot_t sr_service_get_snapshot(void);
```

返回诊断快照，包含 SR 状态、Wake/VAD ready、speech_active、active、最近 wake/speech 时间、当前字节数、duration、RMS、peak。snapshot 不包含 AI 状态、播放状态或 cloud 状态。

## 4. 事件语义

| 事件 | 当前含义 |
| --- | --- |
| `SR_SERVICE_EVENT_WAKE_WORD` | WakeNet 检测到唤醒词。AIService 可据此创建 cloud session 并启动流式音频。 |
| `SR_SERVICE_EVENT_SPEECH_START` | VAD 确认起声。当前只作诊断日志，不触发打断。 |
| `SR_SERVICE_EVENT_SPEECH_END` | VAD 确认语音结束，speech PCM ready。当前主业务不依赖该事件上传。 |
| `SR_SERVICE_EVENT_TIMEOUT` | 本地分段达到 `max_record_ms/max_bytes`，speech PCM ready。不是 cloud timeout。 |
| `SR_SERVICE_EVENT_INTERRUPT` | 预留事件，当前主路径丢弃。 |
| `SR_SERVICE_EVENT_ERROR` | AudioService、AFE、buffer 或内部状态出错。 |

`SPEECH_END/TIMEOUT` 只表示 SR 内部完成一段 VAD 分段。是否上传、丢弃或作为诊断使用由消费者决定；在当前流式 ASR 主路径里，AIService 会取走并释放旧分段 PCM，但不会把它作为普通 turn 或 control_probe 上传。

AIService 当前以 `enable_wake_word=true`、`enable_vad=false` 启动 SRService：WakeNet 仍负责激活 cloud session，AFE mono PCM 仍持续写入 stream ringbuf，业务分段由 Cloud server-side endpointing 完成。本模块默认值仍保留 `enable_vad=true`，用于独立 SR smoke、诊断和 one-shot 回滚验证。

## 5. Ringbuf 策略

```text
AFE fetch result
  -> res->data / res->data_size
  -> stream_ring_write_locked()
  -> AIService sr_service_stream_read()
  -> ws binary PCM
```

关键约束：

- 只写 AFE 输出后的 mono PCM，不上传 ES7210 raw TDM。
- `SR_SERVICE_STREAM_RING_BYTES` 当前为 `32 * 1024`。
- `SR_SERVICE_STREAM_READ_BYTES` 当前为 `2048`。
- ringbuf 丢旧帧，不阻塞 AFE detect task。
- `sr_service_stream_reset()` 在新 `audio_stream_start` 前调用，避免 WakeNet 前后的旧 PCM 混入新流。

## 6. 与 AIService 的边界

- SR 只产出事件和 PCM 数据，不知道 cloud session。
- AIService 消费 `WAKE_WORD` 后创建 session 和 stream。
- AIService TX worker 从 `sr_service_stream_read()` 拉取 PCM 并发送。
- AIService RX worker 消费 cloud 的 `asr_partial/asr_final/turn_cancelled/audio_chunk`。
- 播放打断不由 SR 判断，也不由本地 VAD 直接触发；只响应 cloud 下发的 `turn_cancelled`。

## 7. 验证点

- BOOT 长按后 SR active=true，未唤醒时不连接 cloud。
- WakeNet 能产出 `SR_SERVICE_EVENT_WAKE_WORD`。
- WakeNet 后 `sr_service_stream_read()` 能持续读出非空 mono PCM。
- ringbuf 满时只丢旧帧并记录日志，不阻塞 feed/detect task。
- `SPEECH_START/SPEECH_END/TIMEOUT` 仍可作为诊断事件出现，但不会直接触发上传或取消播放。
- `SR_SERVICE_EVENT_TIMEOUT` 不被当成 AI/cloud timeout。
