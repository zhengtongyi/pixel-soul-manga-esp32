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
components/service/src/sr/sr_service_helpers.c
components/service/src/sr/sr_service_internal.h
```

| 文件 | 职责 |
| --- | --- |
| `sr_service.h` | 对外 API、状态、事件、配置和 snapshot。 |
| `sr_service.c` | 核心主线：public API、ESP-SR backend、feed/detect task、Wake/VAD 状态机。 |
| `sr_service_helpers.c` | 私有辅助：时间/单位换算、buffer/pre-roll、音量统计、AudioService 输入封装、snapshot 小工具。 |
| `sr_service_internal.h` | `src/sr` 内部共享结构和 helper 原型，不属于 public API。 |

公共边界仍然只有 `components/service/include/sr_service.h`。`sr_service_internal.h`
不加入 public include，也不允许 App 或 AIService 直接包含。

### 2.1 源码阅读顺序

建议按下面顺序读代码：

```text
1. sr_service.h
   -> 先看 public API、事件、snapshot 和配置项。

2. sr_service.c
   -> 再看 SRService 主线：start/stop/set_active、ESP-SR backend、feed/detect task、Wake/VAD 状态机。

3. sr_service_helpers.c
   -> 最后看辅助实现：buffer、pre-roll、音量统计、AudioService 输入、状态小工具。
```

拆分原则：

- `sr_service.c` 保留“看一遍就能理解业务流”的代码：任务循环、状态机分支、事件何时产生、public API 生命周期。
- `sr_service_helpers.c` 只放无独立业务决策的辅助代码，允许直接操作 `s_sr`，但不新增对外语义。
- `sr_service_internal.h` 只解决两个 `.c` 文件共享私有结构和 helper 原型的问题，不代表新架构层。
- VAD speech start/end 状态机当前保留在 `sr_service.c`，不要再拆到第三个文件，除非后续它明显膨胀到独立职责。
- 新增 helper 时优先确认是否只是机械辅助；如果它决定 wake/VAD 事件语义，应留在 `sr_service.c`。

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

唯一运行门控。它不是普通 setter，而是 SR task 的运行开关；因此 active 切换会附带 runtime 清理、状态更新和 task notify。SR 不暴露 `set_ai_state()`、`set_playback_active()` 这类业务门控，播放期和 AI 状态过滤由 AIService 消费 SR 事件时处理。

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

和 AIService 的边界：

- SR 只产出 `WAKE_WORD / SPEECH_START / SPEECH_END / TIMEOUT / ERROR`。
- `SPEECH_START` 是否用于打断 `THINKING/SPEAKING` 由 AIService 决定，SR 不知道 cloud turn、TTS 播放或 UI 状态；当前 AIService 只记录 start，等待 speech end 后做 ASR 文本确认。
- `SPEECH_END/TIMEOUT` 只表示 SR 已完成一段 speech PCM，是否上传、丢弃或作为新 turn 处理由消费者决定。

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

### 3.1 生命周期和资源占用

SRService 的生命周期分三层，不要混用：

```text
sr_service_start()
  -> 初始化模型/AFE
  -> 打开 AudioService 输入
  -> 创建 feed/detect task

sr_service_set_active(false)
  -> 挂起 feed/detect 业务循环
  -> 清理 speech/wake runtime
  -> 不释放模型、AFE、AudioService 输入

sr_service_stop()
  -> 停止 task
  -> 销毁 AFE/model
  -> 关闭 AudioService 输入
  -> 释放 buffer
```

产品主链路里，BOOT 长按进入/退出 AI 模式只切 `active`，不反复 start/stop SR。这样唤醒恢复快，也避免频繁加载模型和抢占音频输入。需要释放资源或关闭模块时才调用 `sr_service_stop()`。

### 3.2 speech buffer 所有权

SRService 不是多 turn 队列，只保留最近一次 speech PCM：

```text
SPEECH_START
  -> 从 pre-roll 拷贝起始缓存
  -> 开始累计 speech PCM

SPEECH_END / TIMEOUT
  -> speech PCM ready
  -> 外部调用 sr_service_take_speech_end_audio()
  -> SR 内部当前 speech buffer 清空
```

调用规则：

- 只有收到 `SR_SERVICE_EVENT_SPEECH_END` 或 `SR_SERVICE_EVENT_TIMEOUT` 后才应该 take。
- `sr_service_take_speech_end_audio()` 会复制一份 PCM 给调用方，调用方必须 `sr_service_release_speech_audio()`。
- 如果消费者当前不接受 speech，也要 take/release 掉 pending PCM，避免旧音频跨状态生效；AIService 在 `THINKING/SPEAKING` 会把 speech 作为 `control_probe` 上传，而不是直接丢弃。
- 如果连续产生 speech，SR 只保证最近一次完成的 speech buffer，不提供历史队列。

### 3.3 状态语义

| 状态 | 含义 |
| --- | --- |
| `SR_SERVICE_STATE_DISABLED` | 未启动或 `sr_service_stop()` 后。 |
| `SR_SERVICE_STATE_INIT` | start 过程中，模型/AFE/input/task 尚未全部就绪。 |
| `SR_SERVICE_STATE_LISTENING` | SR active，正在监听 WakeNet/VAD。 |
| `SR_SERVICE_STATE_WAKE_DETECTED` | 刚检测到唤醒词，随后进入 wake suppress 阶段。 |
| `SR_SERVICE_STATE_SPEECH_ACTIVE` | VAD 已确认起声，正在累计 speech PCM。 |
| `SR_SERVICE_STATE_PAUSED` | SR started 但 `active=false`，task 挂起，不产出业务事件。 |
| `SR_SERVICE_STATE_ERROR` | AudioService 输入、AFE、buffer 或内部状态出错。 |

`snapshot.active` 表示 SR 是否运行监听；`snapshot.state` 表示 SR 内部阶段。App 的 AI 模式 active、AIService 的 session_open、cloud_new 的 session 状态都不是 SR 状态。

## 4. 关键配置

`sr_service_config_t` 只保留 SR 自身需要的配置：

| 配置 | 当前默认 | 含义 |
| --- | --- | --- |
| `enable_wake_word` | `true` | 是否启用 WakeNet。 |
| `enable_vad` | `true` | 是否启用 VAD speech 事件。 |
| `start_active` | `true` | start 后初始是否监听；AIService 主链路会设为 `false`。 |
| `speech_start_window_ms` | `96` | SRService 二次起声确认窗口。 |
| `silence_end_window_ms` | `128` | SRService 二次结束确认窗口。 |
| `interrupt_confirm_ms` | `600` | 仅预留 `SR_SERVICE_EVENT_INTERRUPT` 路径；当前主打断入口使用 `SPEECH_END/TIMEOUT` 后的 `control_probe`。 |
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
| `SR_SERVICE_WAKE_DEDUP_US` | `200000` | 防止 WakeNet 连续抖动重复投递唤醒事件。 |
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

板级音频配置变更规则：

- `SR_SERVICE_AFE_INPUT_FORMAT` 必须跟 ES7210 TDM 实测 slot 一致；当前是 `"MRMN"`，不是原始假设里的 `"MMRN"`。
- 如果换板、换 codec、换 TDM slot 或怀疑播放参考失效，先跑 TDM capture smoke，确认 Mic/Ref/Null 位置，再改 input format。
- 不要通过改 VAD 参数掩盖 slot 错误；Ref slot 错会直接影响 AEC、播放期误触发和 ASR 质量。

## 5. VAD/语音问题处理和调优

VAD、唤醒、AEC 和云端 ASR 是一条链路，问题不要一上来就归因到某个门限。当前实测结论是：

- `VAD_MODE_2 + vad_min_speech_ms=256 + SR mic gain=27.0f` 可以压住键盘声/轻敲误触发。
- 正常距离普通说话能触发，但音量太小时仍可能需要靠近或稍大声。
- 当前不启用 AGC、不启用手写 RMS 门限、不启用 SR interrupt 预留路径；播放打断由 AIService 在 `SPEECH_END/TIMEOUT` 后上传 `control_probe` 做 ASR 文本确认，避免把播放语义下沉到 SR。

### 5.1 先定位，不先调参

排查顺序固定为：

```text
1. active 门控
   -> 未进入 AI 模式时 SR active=false，不应产生上层 wake/VAD 行为。

2. 原始链路
   -> 检查 input_format、Mic/Ref slot、SR mic gain、AEC 是否符合硬件实测。

3. SR 日志
   -> 看 vad trace: stage/speech/rms/peak/speech_ms/silence_ms/active/output。

4. SR 事件
   -> 看 SPEECH_START/SPEECH_END 是否产生，以及 duration/bytes 是否合理。

5. AIService/cloud_new
   -> 如果 SR 已产出 speech_end，但没有上传或进入 Agent，应查 AIService 状态过滤和 cloud_new ASR/路由。
```

常见判断：

| 现象 | 优先判断 |
| --- | --- |
| `vad trace speech=0` 且正常说话也不动 | AFE/VAD 输入、mic gain、Mic slot 或说话音量问题。 |
| `speech=1` 但没有 `SPEECH_START` | 起声确认窗口、`vad_min_speech_ms` 或 RMS gate 阻止了事件。 |
| 有 `SPEECH_START` 但迟迟不结束 | 官方 `vad_min_noise_ms` 或 SR `silence_end_window_ms` 太长，先量化延迟再改。 |
| 有 `SPEECH_END` 但没上传 | 不是 SR 问题，查 AIService 是否处于 `LISTENING/THINKING/SPEAKING`，以及 pending SR event 是否被清理。 |
| 播放期 `speech=0 output=1` | AFE/VAD 未确认近端人声，AIService 不会收到 `SPEECH_START`，先看说话音量/时长和 AEC 抑制。 |
| 播放期 `speech=1 output=1` | AFE 后 VAD 已确认播放中近端人声，应随后看到 `SPEECH_START` 进入 AIService。 |
| TTS 播放时误触发 | 优先查播放参考 R、AEC、AIService 状态过滤，不把播放语义重新塞回 SR。 |
| 咳嗽/短噪声进入 Agent | 优先做 cloud_new ASR 后 transcript 过滤，设备侧不因单个噪声样本加 RMS 门限。 |

`vad trace` 日志有节流：静音且未 active 时大约 1 秒一条；speech 或 speech_active 时会更密。排查时优先看 `stage/speech/rms/peak/speech_ms/silence_ms/active/output` 的趋势，不只看单行峰值。当前 `stage=afe` 表示日志来自 ESP-SR AFE fetch 后的单通道结果，不是 AFE 前原始 TDM；`output=1` 表示 AudioService output 正在播放。

播放期会额外输出节流后的 `tdm trace output=1 rms=[slot0,slot1,slot2,slot3] peak=[...]`。这条日志来自 AFE feed 前的 4-slot TDM 原始输入，用来确认 Mic/Ref/Null 是否仍有合理响应：当前 `"MRMN"` 对应 slot0/2 为 mic，slot1 为 playback ref，slot3 为空。

### 5.2 播放打断问题记录

2026-05-20 实机问题定位：SPEAKING 期间只说很短的“停下/别说了”时，日志持续 `speech=0`，本地 SR 没有产出 `SPEECH_START`，因此 AIService 没有可上传的 speech。后续说任意更明显句子可产出 `stage=afe speech=1 output=1` 和 `SPEECH_END`；当前打断策略改为由 AIService 上传 `control_probe`，等 cloud ASR 命中停止短句后再取消旧 turn 并停止播放。

### 5.3 WakeNet 去重和唤醒尾音

WakeNet 命中后 SRService 会做两件事：

```text
1. wake dedup
   -> 200ms 内重复 WakeNet 命中不再重复投递 WAKE_WORD。

2. wake suppress
   -> 丢弃唤醒词尾音，直到出现足够静音，或最长 6000ms 保护窗口结束。
```

这个逻辑属于 SR 自身，不是 AI 播放 guard。它的目标是避免“你好小智”的尾音被 VAD 当成第一轮用户问题上传。

实机配合规则：

- 唤醒词之后不要立刻接任务句；等 greeting 结束并进入 `LISTENING` 再说。
- 如果唤醒后第一句话开头偶尔被吞，先看 wake suppress 和 AIService 进入 `LISTENING` 的时间线。
- 如果 WakeNet 连续报多次，先看 `SR_SERVICE_WAKE_DEDUP_US` 是否生效，再查音频回声和播放参考。

### 5.4 调参顺序

正常距离不够灵敏时，按小步调整：

```text
1. 先确认 SR mic gain 日志是 27.0f，且 Mic slot 有正常响应。
2. 仍偏钝：SR mic gain 可小步试 30.0f。
3. 起声慢：`vad_min_speech_ms` 可从 256 试到 200/160。
4. 仍不够：再评估 `VAD_MODE_1`。
```

键盘声、轻敲或环境噪声误触发时，反向调整：

```text
1. 先保留 `VAD_MODE_2`，观察 `vad trace` 中 speech_ms 是否持续增长。
2. 如果噪声持续被判 speech：`vad_min_speech_ms` 可回到 320。
3. 如果增益导致误触发：SR mic gain 从 27.0f 回到 24.0f。
4. 仍压不住再评估 `VAD_MODE_3`。
```

说完后进入 `THINKING` 延迟明显时，先量化：

```text
SPEECH_END -> submit_sr_turn_audio -> ws send audio start/end -> cloud audio received -> transcript
```

当前策略是官方 VAD 负责主要尾音判断，`SR_SERVICE_SILENCE_END_WINDOW_MS=128` 只做很薄的二次确认。不要轻易把 `vad_min_noise_ms=800` 大幅降低，否则容易截断尾字。

### 5.5 边界归属

SRService 只负责“听到什么”和“何时形成 speech audio”，不负责判断这些音频是否应该进入 AI 业务。

- `LISTENING` 阶段的 SR speech 事件由 `AIService` 作为普通 turn 上传；`THINKING/SPEAKING` 阶段作为 `control_probe` 上传。
- TTS 尾音导致的旧事件，通过 `AIService` 在进入 `LISTENING` 前清空 pending SR event 处理。
- “咳”“嗯”“Ah.”、“c” 这类短 transcript，由 `cloud_new` 做 ASR 后过滤，行为等同空 transcript，不进 Agent/TTS。
- 播放中抢话策略由 `AIService` 消费 `SPEECH_END/TIMEOUT` 后按状态处理；SR 只负责提供诊断信息和事件。

### 5.6 不建议的快速修补

- 不默认启用 AGC：它可能同时拉高人声、底噪和残余回声。
- 不默认加 RMS 门限：正常距离触发率会先受伤，除非日志证明噪声和人声 RMS 分界稳定。
- 不上传 4-channel raw：云端只消费 AFE 后单通道 speech PCM。
- 不把 AI 状态、播放状态、cloud 语义下沉到 SR。
- 不为了一个噪声样本改大范围参数，先用多场景日志确认趋势。

## 6. 任务模型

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

## 7. 事件语义

| 事件 | 含义 |
| --- | --- |
| `SR_SERVICE_EVENT_WAKE_WORD` | 检测到唤醒词。 |
| `SR_SERVICE_EVENT_SPEECH_START` | VAD 确认用户开始说话。 |
| `SR_SERVICE_EVENT_SPEECH_END` | VAD 确认用户说话结束，speech PCM ready。 |
| `SR_SERVICE_EVENT_TIMEOUT` | 达到最大录音时长或字节数，speech PCM ready。 |
| `SR_SERVICE_EVENT_INTERRUPT` | 预留打断事件；当前主链路不启用。 |
| `SR_SERVICE_EVENT_ERROR` | SR 内部错误。 |

`SR_SERVICE_EVENT_TIMEOUT` 只表示“本次 speech 录音达到 `max_record_ms/max_bytes`，PCM ready”。它不是 no-speech timeout，也不是 cloud timeout。设备 recv watchdog、cloud_new idle timeout、服务器繁忙超时都属于 AIService/cloud_new，不属于 SRService。

SRService 不过滤“这个事件是否应该进云端”。当前由 `AIService` 消费事件并按状态过滤：

```text
WAKE_WORD:
  AI enabled 且无 session -> 启动 cloud session

SPEECH_END/TIMEOUT:
  session_open && state == LISTENING -> 取 speech PCM 并上传
  session_open && state in {THINKING, SPEAKING} -> 取 speech PCM 并作为 control_probe 上传
  其他状态 -> 取出并释放 PCM，丢弃事件
```

## 8. 实现和测试边界

`SR_SERVICE_ESP_SR_ENABLED` 和 `SR_SERVICE_HOST_TEST` 的语义：

- 正式固件需要启用 `SR_SERVICE_ESP_SR_ENABLED`，才会初始化 ESP-SR backend、创建 feed/detect task、读取真实麦克风。
- `SR_SERVICE_HOST_TEST` 只给 host tests 暴露 `sr_service_test_feed_wake()` / `sr_service_test_feed_vad()`，用于验证状态机和架构边界。
- host tests 不能证明真实 WakeNet、AEC、VAD、Mic/Ref slot 或音质正确；这些必须靠实机 smoke 和串口日志验证。
- 如果 ESP-SR backend 未启用，`start_audio_input_if_needed_locked()` 会返回 `ESP_ERR_NOT_SUPPORTED`，这不是产品运行形态。

诊断时按这个分层判断：

```text
host/static test
  -> 验证 API 边界、状态机、参数固定、App/AIService 不越界。

firmware build
  -> 验证 ESP-IDF、ESP-SR、codec、CMake 集成。

实机 smoke
  -> 验证唤醒、VAD、AEC、slot、播放参考、正常距离触发和误触发。
```

## 9. 验证点

Host/static：

- `sr_service.h` 不包含 `ai_service.h`。
- `sr_service_internal.h` 不加入 public include，也不被 App/AIService 包含。
- `sr_service_helpers.c` 只承接私有辅助，不新增 public API。
- SR public gate 只有 `sr_service_set_active(bool active)`。
- public audio API 使用 `speech_end/speech` 命名，不出现 `turn`。
- SR private sources 不包含 playback guard、AI state 或 cloud 语义。
- `fetch_with_delay(..., 2000ms)` 返回后仍检查 active。
- `SR_SERVICE_EVENT_TIMEOUT` 不被当成 AI/cloud timeout。
- `SPEECH_START` 只作为 SR 事件产出，不在 SR 内部实现打断或播放状态判断。
- `sr_service_take_speech_end_audio()` 调用后必须释放返回 PCM。

实机 smoke：

- 上电未进入 AI 模式时，说唤醒词不连接 cloud。
- BOOT 长按后 SR active，唤醒词能产出 WAKE_WORD。
- LISTENING 正常说话能产出 SPEECH_START/SPEECH_END。
- `sr_service_take_speech_end_audio()` 返回非空 PCM 和合理 duration。
- 播放期误触发排查优先确认 Ref slot/AEC，不在 SR 加 playback guard。
- 换板或 slot 变化时先跑 TDM capture smoke，再决定是否修改 `"MRMN"`。
- 退出 AI 模式后 SR active=false，wake/VAD 不再触发上层行为。
