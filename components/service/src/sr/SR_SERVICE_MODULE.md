# SRService 模块说明

## 1. 模块定位

`SRService` 是独立的语音前端事件源。它只负责把 `AudioService` 输入、ESP-SR AFE、WakeNet、VAD 和 speech PCM buffer 包装成稳定接口，不理解 AI 会话、云端协议、UI、播放状态或 BOOT 产品语义。

当前链路：

```text
AudioService input
  -> SRService feed task
  -> ESP-SR AFE
  -> SRService detect task
  -> WAKE_WORD / SPEECH_START / SPEECH_END / TIMEOUT / ERROR
  -> 外部消费者在 SPEECH_END/TIMEOUT 后取走 speech PCM
```

SRService 负责：

- 打开受控的 `AudioService` 麦克风输入。
- 初始化 ESP-SR model、AFE、WakeNet、VAD。
- 按单一 active 门控挂起或恢复 feed/detect task。
- 产出 wake/VAD 事件。
- 管理最近一次 speech_end PCM buffer 和 pre-roll。
- 维护 `sr_service_snapshot_t` 供诊断读取。

SRService 不负责：

- 不连接 cloud_new，不生成 `session_id / turn_id`。
- 不调用 `AIService`，也不包含 `ai_service.h`。
- 不处理播放状态，不做 playback guard。
- 不操作 UI，不决定 BOOT/KEY 行为。
- 不判断 speech 是否应该上传；消费者按自身状态过滤。

`wake_suppress` 保留在 SRService 内部，因为它是唤醒词尾音抑制，属于语音前端自身逻辑，不是 AI 播放语义。

## 2. 文件边界

```text
components/service/include/sr_service.h
components/service/src/sr/sr_service.c
```

| 文件 | 职责 |
| --- | --- |
| `sr_service.h` | 对外 API、状态、事件、配置和 snapshot。 |
| `sr_service.c` | AudioService 输入、ESP-SR backend、feed/detect task、Wake/VAD 状态机、speech PCM 生命周期。 |

## 3. Public API

### `sr_service_config_init_defaults()`

```c
void sr_service_config_init_defaults(sr_service_config_t *config);
```

填充默认配置。当前默认 `start_active=true`，但主链路由 `AIService` 启动 SR 时会改为 `false`，上电后 SR task 创建但不监听，等待 `ai_service_set_enabled(true)` 间接调用 `sr_service_set_active(true)`。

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

唯一运行门控：

```text
active=false:
  feed/detect task 挂起等待 task notify
  清理 speech_active、pending speech audio、wake suppress
  不调用 AFE fetch 轮询

active=true:
  通知 feed/detect task 恢复
  必要时 reset AFE buffer
  正常产出 Wake/VAD 事件
```

detect task 在 `fetch_with_delay(..., 2000ms)` 返回后会二次检查 active。这样 BOOT 退出如果发生在 fetch 等待期间，旧帧最多只会被丢弃，不会继续向外投递事件。

### `sr_service_take_speech_end_audio()`

```c
esp_err_t sr_service_take_speech_end_audio(uint8_t **data,
                                           size_t *size,
                                           uint32_t *duration_ms);
```

在 `SR_SERVICE_EVENT_SPEECH_END` 或 `SR_SERVICE_EVENT_TIMEOUT` 后读取最近一次完整 speech PCM。成功后 buffer 所有权转给调用方，调用方用完必须调用 `sr_service_release_speech_audio()`。

命名使用 `speech_end`，避免把 SRService 和 AI turn 语义绑定。是否生成 AI turn、是否上传 cloud，由消费者决定。

### `sr_service_release_speech_audio()`

```c
void sr_service_release_speech_audio(uint8_t *data);
```

释放 `sr_service_take_speech_end_audio()` 返回的 PCM buffer。

### `sr_service_get_snapshot()`

```c
sr_service_snapshot_t sr_service_get_snapshot(void);
```

返回诊断快照，包含 SR 状态、Wake/VAD ready、speech_active、active、最近 wake/speech 时间、当前字节数、duration、RMS、peak。snapshot 不包含 AI 状态、播放状态或 cloud 状态。

## 4. 关键配置

`sr_service_config_t` 只保留 SR 自身需要的配置：

| 配置 | 当前默认 | 含义 |
| --- | --- | --- |
| `enable_wake_word` | `true` | 是否启用 WakeNet。 |
| `enable_vad` | `true` | 是否启用 VAD speech 事件。 |
| `start_active` | `true` | start 后初始是否监听；AIService 主链路会设为 `false`。 |
| `speech_start_window_ms` | `96` | SRService 二次起声确认窗口。 |
| `silence_end_window_ms` | `128` | SRService 二次结束确认窗口。 |
| `interrupt_confirm_ms` | `600` | 预留打断确认窗口；当前 AIService 不启用 SPEAKING 抢话。 |
| `speech_start_min_rms` | `0` | 不叠加手写 RMS 门限，避免压低正常距离触发率。 |
| `max_record_ms` | `10000` | 单次 speech 最长录音时长。 |
| `max_bytes` | `32000 * 10` | 单次 speech 最大 PCM 字节数，约 10 秒 16k/16-bit/mono。 |
| `pre_roll_ms` | `500` | VAD 起声前缓存，避免吞首字。 |

固定音频与 AFE 配置：

| 配置 | 当前值 | 原因 |
| --- | --- | --- |
| `SR_SERVICE_SAMPLE_RATE_HZ` | `16000` | ESP-SR 和 cloud_new ASR 当前按 16k 链路处理。 |
| `SR_SERVICE_INPUT_CHANNEL_COUNT` | `4` | ES7210 RX 使用 4-slot TDM。 |
| `SR_SERVICE_CHANNEL_COUNT` | `1` | AFE fetch 输出单通道，云端只上传处理后人声。 |
| `SR_SERVICE_AFE_INPUT_FORMAT` | `"MRMN"` | 当前实测 slot 为 Mic / Reference / Mic / Null。 |
| `SR_SERVICE_FETCH_TIMEOUT_MS` | `2000` | active 时贴近 ESP-SR 默认 fetch 等待，优先保证 WakeNet/VAD 稳定。 |
| `SR_SERVICE_WAKE_SUPPRESS_MS` | `6000` | 唤醒后抑制尾音进入 speech。 |
| SR mic gain | `27.0f` | SR 专用输入增益，小幅改善正常距离 VAD，不改全局 AudioService 默认。 |

当前 AFE 关键项：

| 配置 | 当前值 | 原因 |
| --- | --- | --- |
| `AFE_TYPE_FD` | enabled | 全双工场景，播放时仍保留唤醒/VAD/采集能力。 |
| `AFE_MODE_HIGH_PERF` | enabled | 优先保证 AEC/VAD/WakeNet 效果。 |
| `aec_init` | `true` | 使用播放参考抑制设备自身 TTS 回声。 |
| `aec_mode` | `AEC_MODE_FD_LOW_COST` | 在全双工效果和 S3 资源之间取平衡。 |
| `aec_nlp_level` | `AEC_NLP_LEVEL_AGGR` | 压低残余回声，同时避免过度吞近端人声。 |
| `se_init` | `true` | 双麦增强。 |
| `ns_init` | `true` | 降低环境噪声和键盘声误触发。 |
| `vad_mode` | `VAD_MODE_2` | 当前实测能压住键盘声，正常距离稍大声可触发。 |
| `vad_min_speech_ms` | `256` | 比 320ms 灵敏，仍比 128ms 稳。 |
| `vad_min_noise_ms` | `800` | 主要尾音判定交给官方 VAD。 |
| `vad_delay_ms` | `256` | 配合 pre-roll 降低首字丢失。 |
| `agc_init` | `false` | 避免本地 AGC 拉高残余回声和底噪。 |
| `output_playback_channel` | `false` | 云端不需要播放参考通道。 |

## 5. 任务模型

```text
sr_feed_task:
  wait active
  audio_service_read_input()
  active 二次检查
  afe_handle->feed()

sr_detect_task:
  wait active
  reset AFE buffer if needed
  fetch_with_delay(2000ms)
  active 二次检查
  WakeNet/VAD 状态机
  active 三次检查
  emit event
```

这里故意保留 2000ms fetch timeout。inactive 时 task 不再短轮询，CPU 更低；active 时避免过短 timeout 影响 WakeNet/VAD 稳定。退出 AI 模式的响应由二次 active 检查保证，不处理旧帧。

## 6. 事件语义

| 事件 | 含义 |
| --- | --- |
| `SR_SERVICE_EVENT_WAKE_WORD` | 检测到唤醒词。 |
| `SR_SERVICE_EVENT_SPEECH_START` | VAD 确认用户开始说话。 |
| `SR_SERVICE_EVENT_SPEECH_END` | VAD 确认用户说话结束，speech PCM ready。 |
| `SR_SERVICE_EVENT_TIMEOUT` | 达到最大录音时长或字节数，speech PCM ready。 |
| `SR_SERVICE_EVENT_INTERRUPT` | 预留打断事件；当前主链路不启用。 |
| `SR_SERVICE_EVENT_ERROR` | SR 内部错误。 |

SRService 不过滤“这个事件是否应该进云端”。当前由 `AIService` 消费事件并按状态过滤：

```text
WAKE_WORD:
  AI enabled 且无 session -> 启动 cloud session

SPEECH_END/TIMEOUT:
  session_open && state == LISTENING -> 取 speech PCM 并上传
  其他状态 -> 取出并释放 PCM，丢弃事件
```

## 7. 验证点

Host/static：

- `sr_service.h` 不包含 `ai_service.h`。
- SR public gate 只有 `sr_service_set_active(bool active)`。
- public audio API 使用 `speech_end/speech` 命名，不出现 `turn`。
- `sr_service.c` 不包含 playback guard、AI state 或 cloud 语义。
- `fetch_with_delay(..., 2000ms)` 返回后仍检查 active。

实机 smoke：

- 上电未进入 AI 模式时，说唤醒词不连接 cloud。
- BOOT 长按后 SR active，唤醒词能产出 WAKE_WORD。
- LISTENING 正常说话能产出 SPEECH_START/SPEECH_END。
- `sr_service_take_speech_end_audio()` 返回非空 PCM 和合理 duration。
- 退出 AI 模式后 SR active=false，wake/VAD 不再触发上层行为。
