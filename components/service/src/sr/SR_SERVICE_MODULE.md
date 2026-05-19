# SRService 模块说明

## 1. 模块定位

SRService 负责把设备侧语音识别前端能力包装成一个稳定的唤醒词、VAD、语音 turn 捕获 Service。

它不要求 AppCore 或 AIService 直接理解 ESP-SR AFE、WakeNet、VAD、pre-roll、播放回声保护、录音超时、PCM buffer 生命周期等细节。上层只需要：

```text
1. 启动 SRService。
2. 接收 wake/speech_start/speech_end/error 等 SR 事件。
3. 在 speech_end 后取走一轮 turn PCM。
4. 把 PCM 交给 AIService。
5. 在 AI 播放或暂停时通知 SRService 更新状态。
```

当前链路是：

```text
AudioService input
  -> SRService feed task
  -> ESP-SR AFE
  -> SRService detect task
  -> WakeNet / VAD decision
  -> SRService turn buffer
  -> AppCore callback
  -> AIService submit PCM turn
```

SRService 的边界：

```text
SRService 负责：
  - 占用 AudioService 麦克风输入。
  - 启动 ESP-SR feed/detect 后台任务。
  - 检测 wake word。
  - 用 VAD 判断 speech start / speech end。
  - 管理一轮 turn PCM buffer。
  - 维护 sr_service_snapshot_t。
  - 在 AI 播放期间做 playback guard，降低回声误触发。

SRService 不负责：
  - 连接云端。
  - 发送 PCM 到 cloud_new。
  - 播放 AI 回复。
  - 决定 UI 展示。
  - 决定 BOOT/KEY 的产品行为。
```

## 2. 文件结构

```text
components/service/include/sr_service.h
components/service/src/sr/sr_service.c
```

职责划分：

| 文件 | 作用 |
| --- | --- |
| `sr_service.h` | 对外公开 SRService API、状态、事件、配置、snapshot。 |
| `sr_service.c` | SRService 主逻辑：AudioService 输入、ESP-SR backend、wake/VAD 状态机、turn PCM buffer。 |

## 2.1 配置来源

SRService 的配置分成两类：

```text
1. 对上层可调的 sr_service_config_t：
   是否启用 WakeNet/VAD、模型名、VAD 二次确认窗口、turn buffer、pre-roll、播放保护。

2. SRService 内部固定的硬件/AFE 参数：
   AudioService 输入格式、ES7210 TDM 通道数、ESP-SR AFE 输入格式、AEC/VAD/WakeNet 细项。
```

这样划分的原因：

```text
上层 App 只应该表达产品策略，比如是否启用唤醒、最多录多久、播放后保护多久。
硬件 slot、AFE 类型、AEC 模式、mic gain 这类参数必须跟板级音频链路绑定，
如果开放给上层，会让 App 误以为可以随业务随意切换，反而更难排查音频问题。
```

当前对上层暴露的默认配置在 `sr_service.h` 中定义：

| 配置项 | 当前值 | 含义 | 配置原因 |
| --- | --- | --- | --- |
| `SR_SERVICE_MODEL_PARTITION_LABEL` | `"model"` | ESP-SR 模型分区名。 | 固件分区表中模型分区固定为 `model`。 |
| `SR_SERVICE_WAKENET_MODEL_NAME` | `"wn9s_nihaoxiaozhi"` | 唤醒词模型名。 | 当前产品默认唤醒词是“你好，小智”。 |
| `SR_SERVICE_SPEECH_START_WINDOW_MS` | `96` | SRService 自己的语音开始二次确认窗口。 | 主要起声判定交给 ESP-SR `vad_min_speech_ms=256`；这里只保留薄确认层，降低 VAD 到上传的额外延迟。 |
| `SR_SERVICE_SILENCE_END_WINDOW_MS` | `128` | SRService 自己的语音结束二次静音窗口。 | ESP-SR `vad_min_noise_ms=800` 已经负责主要尾音判定；这里缩短二次等待，让 `SPEECH_END -> THINKING` 更快。 |
| `SR_SERVICE_INTERRUPT_CONFIRM_MS` | `600` | 打断路径确认窗口。 | 当前打断路径保守关闭，先保留配置和状态机入口。 |
| `SR_SERVICE_SPEECH_START_MIN_RMS` | `0` | 本地 RMS 起声门限。 | 暂不叠加手写能量门限，避免和 ESP-SR VAD 双重门限导致正常距离说话难触发。 |
| `SR_SERVICE_MAX_RECORD_MS` | `10000` | 单轮最长录音时间。 | 防止异常 VAD 或长按式说话导致 turn buffer 无界增长。 |
| `SR_SERVICE_MAX_AUDIO_BYTES` | `32000 * 10` | 单轮最大 PCM 字节数。 | 对应 16kHz / 16-bit / mono 约 10 秒音频。 |
| `SR_SERVICE_PRE_ROLL_MS` | `500` | 语音开始前缓存。 | VAD 起声有确认延迟，用 500ms pre-roll 补回句首，避免丢第一个字。 |
| `SR_SERVICE_PLAYBACK_IGNORE_MS` | `500` | 播放结束后的保护窗口。 | 抑制 TTS 尾音、腔体回声和功放残响引起的误触发。 |
| `SR_SERVICE_WAKE_SUPPRESS_MS` | `6000` | 唤醒后的尾音抑制上限。 | 防止 wake greeting 或唤醒词尾音继续触发 VAD；进入 `LISTENING` 时会清理旧抑制窗口。 |

当前 SRService 内部固定音频输入配置：

| 配置项 | 当前值 | 含义 | 配置原因 |
| --- | --- | --- | --- |
| `SR_SERVICE_SAMPLE_RATE_HZ` | `16000` | AudioService 输入采样率。 | ESP-SR AFE 和 cloud_new ASR 当前都按 16k 语音链路处理。 |
| `SR_SERVICE_BITS_PER_SAMPLE` | `16` | 输入采样位宽。 | ESP-SR AFE 要求 16-bit signed PCM。 |
| `SR_SERVICE_FRAME_SAMPLES` | `512` | AudioService 每帧采样数。 | 匹配现有 I2S/AudioService 帧模型，控制任务调度开销和延迟。 |
| `SR_SERVICE_INPUT_CHANNEL_COUNT` | `4` | ES7210 原始输入通道数。 | AEC 需要麦克风和播放参考；当前 RX 使用 4-slot TDM。 |
| `SR_SERVICE_CHANNEL_COUNT` | `1` | AFE fetch 后输出通道数。 | 云端只上传 AFE 处理后的单通道 PCM，不上传 4-channel raw。 |
| `SR_SERVICE_AFE_INPUT_FORMAT` | `"MRMN"` | AFE 输入通道含义：Mic / Reference / Mic / Null。 | 按当前 ES7210 TDM 实测 slot 顺序配置；不是按原理图猜测。若后续 dump 证明 slot 顺序变化，只改这个宏和对应验证。 |
| `SR_SERVICE_MIC_GAIN_DB` | `27.0f` | SR 专用麦克风增益。 | 全局 AudioService 默认仍是 24dB；SR 链路小幅增加到 27dB，改善正常距离 VAD 触发，不影响其他录音 smoke。 |
| `AUDIO_SERVICE_SR_AEC_MIC_SELECT` | Service 配置 | SR 输入选择的 ES7210 mic 组合。 | SRService 通过 AudioService 获取带参考通道的输入，不直接操作 codec。 |

当前 ESP-SR AFE 关键配置在 `sr_service.c` 中固定：

| 配置项 | 当前值 | 含义 | 配置原因 |
| --- | --- | --- | --- |
| `AFE_TYPE_FD` | enabled | 全双工 AFE 类型。 | 目标是播放时仍能保持唤醒/VAD/采集能力，不能只按半双工 SR 场景配置。 |
| `AFE_MODE_HIGH_PERF` | enabled | AFE 高性能模式。 | 当前优先保证 AEC/VAD/WakeNet 效果，资源不足时再降档。 |
| `aec_init` | `true` | 开启声学回声消除。 | 播放 TTS 时需要用参考通道抵消设备自身声音。 |
| `aec_mode` | `AEC_MODE_FD_LOW_COST` | 全双工低资源 AEC。 | 在全双工效果和 ESP32-S3 CPU 占用之间取平衡。 |
| `aec_filter_length` | `4` | AEC 滤波器长度。 | 小型桌面设备的默认起点，资源占用可控。 |
| `aec_nlp_level` | `AEC_NLP_LEVEL_AGGR` | 残余回声非线性抑制强度。 | 当前以压住 TTS 回声误触发为优先，暂不用 `VERYAGGR`，避免吞近端人声。 |
| `se_init` | `true` | 开启双麦语音增强。 | 当前有两路真实 mic，开启后由 AFE 做更合适的双麦处理。 |
| `ns_init` | `true` | 开启降噪。 | 降低环境噪声和键盘声进入 VAD/ASR 的概率。 |
| `wakenet_mode` | `DET_MODE_2CH_90` | 双通道唤醒检测模式。 | 先取较稳的双麦唤醒档，避免误唤醒过多。 |
| `vad_mode` | `VAD_MODE_2` | ESP-SR VAD 严格度。 | 实测键盘声误触发明显下降，同时正常距离大声一点仍可触发。 |
| `vad_min_speech_ms` | `256` | ESP-SR 起声确认时间。 | 比 320ms 更灵敏，改善正常距离触发；仍比 128ms 稳，避免噪声回归。 |
| `vad_min_noise_ms` | `800` | ESP-SR 结束静音确认时间。 | 主要尾音判定交给官方 VAD，避免句尾被截断。 |
| `vad_delay_ms` | `256` | AFE VAD cache 延迟。 | 配合 pre-roll，降低首字丢失风险。 |
| `agc_init` | `false` | 不启用本地 AGC。 | 云端 ASR 可能已有增益/归一化，本地 AGC 容易把残余回声和底噪一起拉高。 |
| `memory_alloc_mode` | `AFE_MEMORY_ALLOC_MORE_PSRAM` | AFE 内存尽量放 PSRAM。 | 内部 RAM 留给 I2S DMA、Wi-Fi、任务栈和实时队列。 |
| `fixed_output_channel` | `false` | 不固定输出单一路 mic。 | 保留双麦处理选择空间。 |
| `output_playback_channel` | `false` | fetch 输出不带播放参考通道。 | 云端只需要处理后的人声单通道 PCM。 |

## 3. 对外接口

### 3.1 `sr_service_config_init_defaults()`

```c
void sr_service_config_init_defaults(sr_service_config_t *config);
```

作用：

```text
填充 SRService 默认配置。
```

默认值包括：

```text
enable_wake_word = true
enable_vad = true
model_partition_label = "model"
wakenet_model_name = "wn9s_nihaoxiaozhi"
speech_start_window_ms = 96
silence_end_window_ms = 128
interrupt_confirm_ms = 600
speech_start_min_rms = 0
max_record_ms = 10000
max_bytes = 32000 * 10
pre_roll_ms = 500
playback_ignore_ms = 500
```

典型用途：

```text
sr_service_config_t config;
sr_service_config_init_defaults(&config);
sr_service_start(&config, on_sr_event, ctx);
```

### 3.2 `sr_service_start()`

```c
esp_err_t sr_service_start(const sr_service_config_t *config,
                           sr_service_event_cb_t cb,
                           void *cb_ctx);
```

作用：

```text
启动 SRService，打开 AudioService 输入，初始化 ESP-SR backend，并创建 feed/detect 任务。
```

入参：

| 参数 | 作用 |
| --- | --- |
| `config` | SR 配置；可传 NULL 使用默认值。 |
| `cb` | SR 事件回调，可以为 NULL。 |
| `cb_ctx` | 回调上下文，SRService 不解释，只原样传回。 |

内部主要步骤：

```text
1. 解析默认配置和调用方配置。
2. 创建/初始化 SRService 内部状态和锁。
3. 分配 feed buffer、turn buffer、pre-roll buffer。
4. 通过 audio_service_start_input(&input, &input_token) 打开麦克风。
5. 初始化 ESP-SR model / AFE / WakeNet / VAD backend。
6. 创建 sr_feed_task。
7. 创建 sr_detect_task。
8. snapshot.state 进入 LISTENING。
```

重要逻辑：

```text
SRService 是麦克风输入的主要业务使用方。
```

失败分支：

```text
AudioService 输入打开失败 -> SRService start 失败
ESP-SR backend 初始化失败 -> start 失败或进入 ERROR
buffer 分配失败 -> ESP_ERR_NO_MEM
任务创建失败 -> start 失败
```

### 3.3 `sr_service_stop()`

```c
esp_err_t sr_service_stop(void);
```

作用：

```text
停止 SRService，关闭任务和麦克风输入，并释放 SR 相关资源。
```

内部主要步骤：

```text
1. 设置 stop_requested。
2. 等待或触发 feed/detect task 退出。
3. 停止 ESP-SR backend。
4. 携带 input_token 关闭 AudioService input。
5. 清理 buffer。
6. snapshot.state 进入 DISABLED。
```

重要逻辑：

```text
stop 后不再产生 wake/VAD/turn 事件。
```

### 3.4 `sr_service_pause()`

```c
esp_err_t sr_service_pause(void);
```

作用：

```text
暂停 SR 事件判断。
```

当前语义：

```text
麦克风和后台任务可以继续存在，但 wake/VAD 逻辑会忽略输入或不产生业务事件。
```

典型用途：

```text
1. 某些页面或模式不希望语音唤醒。
2. 临时避免 SR 干扰。
```

### 3.5 `sr_service_resume()`

```c
esp_err_t sr_service_resume(void);
```

作用：

```text
恢复 SR 事件判断。
```

恢复后：

```text
snapshot.paused=false
state 回到 LISTENING 或当前合适状态
```

### 3.6 `sr_service_set_ai_state()`

```c
esp_err_t sr_service_set_ai_state(ai_service_state_t state);
```

作用：

```text
让 SRService 知道 AIService 当前状态，用于决定是否接受语音 turn。
```

重要逻辑：

```text
当前设计中，只有 AI 处于 LISTENING 时，SRService 才应把 VAD 完成的一轮语音当成有效 turn。
```

典型状态关系：

```text
AI IDLE      -> SR 可听 wake，但不提交普通 turn。
AI LISTENING -> SR 可产生 speech_start/speech_end/turn PCM。
AI THINKING  -> SR 不应产生新 turn。
AI SPEAKING  -> SR 做 playback guard，避免回声误触发。
AI ERROR     -> SR 不应继续提交 turn。
```

### 3.7 `sr_service_set_playback_active()`

```c
esp_err_t sr_service_set_playback_active(bool active);
```

作用：

```text
通知 SRService 当前扬声器播放是否活跃。
```

重要逻辑：

```text
播放活跃时，SRService 会进入 playback guard 或抑制 VAD，避免把设备自己的 TTS 播放当成用户说话。
```

播放结束后：

```text
会保留一小段 playback_ignore_ms 保护窗口。
```

### 3.8 `sr_service_take_turn_audio()`

```c
esp_err_t sr_service_take_turn_audio(uint8_t **data,
                                     size_t *size,
                                     uint32_t *duration_ms);
```

作用：

```text
取走最近一轮 VAD 完成的语音 PCM。
```

入参/出参：

| 参数 | 作用 |
| --- | --- |
| `data` | 输出 PCM buffer 指针。 |
| `size` | 输出 PCM 字节数。 |
| `duration_ms` | 输出该轮语音时长。 |

重要逻辑：

```text
调用成功后，buffer 生命周期转交给调用方。
调用方用完必须调用 sr_service_release_turn_audio(data)。
```

典型用法：

```text
SR_SERVICE_EVENT_SPEECH_END
  -> sr_service_take_turn_audio(&data, &size, &duration)
  -> ai_service_submit_pcm_turn(data, size, duration)
  -> sr_service_release_turn_audio(data)
```

注意：

```text
实际是否可以立即 release，取决于 AIService submit 是否复制 PCM。
当前 AIService submit_pcm_turn 会复制 PCM 到命令结构，因此提交后可以释放 SR buffer。
```

### 3.9 `sr_service_release_turn_audio()`

```c
void sr_service_release_turn_audio(uint8_t *data);
```

作用：

```text
释放由 sr_service_take_turn_audio() 转交给调用方的 PCM buffer。
```

特点：

```text
data 为 NULL 时直接返回。
```

### 3.10 `sr_service_get_snapshot()`

```c
sr_service_snapshot_t sr_service_get_snapshot(void);
```

作用：

```text
读取当前 SR 快照。
```

特点：

```text
1. 返回值是 snapshot 拷贝。
2. 包含 state、wake/vad ready、speech_active、playback_guard、当前音频统计等。
```

## 4. Snapshot 数据模型

`sr_service_snapshot_t` 是 SRService 给上层看的完整状态。

```c
typedef struct {
    sr_service_state_t state;
    bool wake_ready;
    bool vad_ready;
    bool speech_active;
    bool playback_guard;
    bool paused;
    esp_err_t last_error;

    int64_t last_wake_ms;
    int64_t last_speech_start_ms;
    int64_t last_speech_end_ms;

    size_t current_bytes;
    uint32_t current_duration_ms;

    uint32_t rms;
    int16_t peak;
} sr_service_snapshot_t;
```

字段说明：

| 字段 | 说明 |
| --- | --- |
| `state` | 当前 SR 状态。 |
| `wake_ready` | WakeNet 是否 ready。 |
| `vad_ready` | VAD 是否 ready。 |
| `speech_active` | 当前是否处于一轮用户说话中。 |
| `playback_guard` | 是否处于播放保护窗口。 |
| `paused` | 是否暂停 SR 事件判断。 |
| `last_error` | 最近一次错误。 |
| `last_wake_ms` | 最近唤醒时间。 |
| `last_speech_start_ms` | 最近语音开始时间。 |
| `last_speech_end_ms` | 最近语音结束时间。 |
| `current_bytes` | 当前 turn 已缓存字节数。 |
| `current_duration_ms` | 当前 turn 时长。 |
| `rms` | 最近输入帧 RMS。 |
| `peak` | 最近输入帧峰值。 |

Snapshot 的意义：

```text
Service 把语音前端状态整理成 App/UI/Info 可直接查看的数据。
AIService 不需要理解 WakeNet/VAD 内部状态。
```

## 5. 状态模型

当前 SR 状态枚举：

```c
typedef enum {
    SR_SERVICE_STATE_DISABLED = 0,
    SR_SERVICE_STATE_INIT,
    SR_SERVICE_STATE_LISTENING,
    SR_SERVICE_STATE_WAKE_DETECTED,
    SR_SERVICE_STATE_SPEECH_ACTIVE,
    SR_SERVICE_STATE_PLAYBACK_GUARD,
    SR_SERVICE_STATE_PAUSED,
    SR_SERVICE_STATE_ERROR,
} sr_service_state_t;
```

状态含义：

| 状态 | 含义 |
| --- | --- |
| `DISABLED` | SR 未运行或已停止。 |
| `INIT` | SR 初始化中。 |
| `LISTENING` | 正在监听唤醒词/VAD。 |
| `WAKE_DETECTED` | 刚检测到唤醒词。 |
| `SPEECH_ACTIVE` | 正在采集一轮用户语音。 |
| `PLAYBACK_GUARD` | 播放保护窗口中，抑制回声误触发。 |
| `PAUSED` | SR 暂停。 |
| `ERROR` | SR 出错。 |

典型状态流：

```text
正常启动：

DISABLED
  -> INIT
  -> LISTENING
```

```text
唤醒后一轮对话：

LISTENING
  -> WAKE_DETECTED
  -> SPEECH_ACTIVE
  -> LISTENING
```

```text
AI 播放期间：

LISTENING / SPEECH_ACTIVE
  -> PLAYBACK_GUARD
  -> LISTENING
```

```text
暂停恢复：

LISTENING
  -> PAUSED
  -> LISTENING
```

## 6. 事件模型

SRService 对上层输出事件：

```c
typedef enum {
    SR_SERVICE_EVENT_WAKE_WORD = 0,
    SR_SERVICE_EVENT_SPEECH_START,
    SR_SERVICE_EVENT_SPEECH_END,
    SR_SERVICE_EVENT_INTERRUPT,
    SR_SERVICE_EVENT_TIMEOUT,
    SR_SERVICE_EVENT_ERROR,
} sr_service_event_t;
```

事件含义：

| 事件 | 含义 |
| --- | --- |
| `WAKE_WORD` | 检测到唤醒词。 |
| `SPEECH_START` | VAD 判定用户开始说话。 |
| `SPEECH_END` | VAD 判定用户说话结束，通常可以取 turn PCM。 |
| `INTERRUPT` | 打断路径事件，当前代码保守关闭。 |
| `TIMEOUT` | 单轮录音超过最大时长或最大字节数。 |
| `ERROR` | SR 内部错误。 |

事件设计原则：

```text
Event 是边沿事实，只通知一次。
Snapshot 是当前状态，可随时读取。
```

## 7. 任务模型

SRService 在 ESP-SR backend 启用时包含两个后台任务：

```text
任务 1：sr_feed_task
任务 2：sr_detect_task
```

### 7.1 `sr_feed_task`

作用：

```text
从 AudioService 持续读取麦克风 PCM，并 feed 给 ESP-SR AFE。
```

循环逻辑：

```text
sr_feed_task()
  while !stop_requested:
    1. audio_service_read_input(input_token, feed_buf, feed_bytes, timeout)
    2. read 失败 -> report error -> break
    3. read 字节数不足一帧 -> continue
    4. afe_handle->feed(afe_data, feed_buf)
    5. feed 失败 -> 打 warning
  task exit
```

### 7.2 `sr_detect_task`

作用：

```text
从 ESP-SR AFE 获取识别结果，并驱动 WakeNet/VAD 状态机。
```

循环逻辑：

```text
sr_detect_task()
  while !stop_requested:
    1. afe_handle->fetch(afe_data)
    2. 解析 wake result / vad result / audio frame
    3. process_wake_locked()
    4. process_vad_locked()
    5. 根据状态发事件或缓存 turn PCM
  task exit
```

ASCII 流程：

```text
AudioService input
  |
  v
sr_feed_task
  |
  v
AFE feed
  |
  v
AFE fetch
  |
  v
sr_detect_task
  |
  v
WakeNet / VAD decision
  |
  +-- wake word     -> WAKE_WORD event
  +-- speech start  -> SPEECH_START event
  +-- speech end    -> SPEECH_END event + turn buffer ready
  +-- timeout/error -> TIMEOUT/ERROR event
```

## 8. VAD / turn 逻辑

### 8.1 语音开始

```text
VAD 检测到持续语音
  |
  v
持续时间 >= speech_start_window_ms ?
  |-- no  -> 继续观察
  |-- yes -> speech_active=true，发送 SPEECH_START
```

当前默认：

```text
ESP-SR vad_min_speech_ms = 256
SRService speech_start_window_ms = 96
```

### 8.2 pre-roll

SRService 会保留一小段用户开始说话前的 PCM：

```text
pre_roll_ms = 500
```

作用：

```text
避免 VAD 判断延迟导致用户开头几个字被截掉。
```

### 8.3 语音结束

```text
speech_active=true
  |
  v
VAD 检测到持续静音
  |
  v
静音持续 >= silence_end_window_ms ?
  |-- no  -> 继续录音
  |-- yes -> speech_active=false，发送 SPEECH_END，turn PCM ready
```

当前默认：

```text
ESP-SR vad_min_noise_ms = 800
SRService silence_end_window_ms = 128
```

### 8.4 最大录音限制

单轮 turn 限制：

```text
max_record_ms = 10000
max_bytes = 32000 * 10
```

触发任一条件：

```text
发送 TIMEOUT 事件，结束当前 turn。
```

## 9. AI 状态和播放保护

### 9.1 AI 状态约束

当前设计原则：

```text
只有 AI_SERVICE_STATE_LISTENING 时，SRService 才把 VAD 完成的用户语音当作有效 turn。
```

这避免：

```text
1. AI 正在 THINKING 时重复提交 turn。
2. AI 正在 SPEAKING 时把自己的播放误当用户输入。
3. AI 未激活时普通环境声音触发云端请求。
```

### 9.2 playback guard

播放期间：

```text
sr_service_set_playback_active(true)
  -> playback_guard=true
  -> 抑制 VAD turn
```

播放结束后：

```text
保留 playback_ignore_ms 保护窗口
```

作用：

```text
减少扬声器尾音、设备腔体回声导致的误触发。
```

### 9.3 打断路径

当前代码中：

```text
should_use_interrupt_path_locked() -> false
```

也就是说：

```text
SR 层当前不主动走 barge-in interrupt 路径。
```

如果未来要支持用户说话打断 AI 播放，应在产品交互和 AudioService output token 释放/抢占策略明确后再打开。

## 10. 上层使用顺序

典型 AppCore 使用方式：

```text
app_core_start()
  |
  v
sr_service_config_init_defaults(&config)
  |
  v
sr_service_start(&config, on_sr_event, ctx)
  |
  v
SR_SERVICE_EVENT_WAKE_WORD
  |
  v
ai_service_activate()
  |
  v
AI enters LISTENING
  |
  v
sr_service_set_ai_state(AI_SERVICE_STATE_LISTENING)
  |
  v
SR_SERVICE_EVENT_SPEECH_END
  |
  v
sr_service_take_turn_audio(&data, &size, &duration)
  |
  v
ai_service_submit_pcm_turn(data, size, duration)
  |
  v
sr_service_release_turn_audio(data)
```

播放状态同步：

```text
AI starts speaking
  -> sr_service_set_ai_state(AI_SERVICE_STATE_SPEAKING)
  -> sr_service_set_playback_active(true)

AI done speaking
  -> sr_service_set_playback_active(false)
  -> sr_service_set_ai_state(AI_SERVICE_STATE_LISTENING)
```

上层不应该：

```text
1. 直接从 AudioService 读取麦克风给 AIService，绕过 SRService。
2. 直接操作 ESP-SR AFE/WakeNet/VAD。
3. 在 UI 层判断 VAD 开始/结束。
4. 在 SRService 中连接云端或播放 TTS。
```

## 11. 重要设计取舍

### 11.1 SRService 是 turn PCM owner

取消 KEY 直接驱动录音后，SRService 是语音 turn 的自然 owner。

```text
KEY/BOOT 只产生按键事件。
SRService 负责语音开始/结束和 PCM turn。
AIService 负责云端会话和播放。
```

### 11.2 VAD 完成后再提交完整 PCM

当前设计是：

```text
SRService 缓存一轮完整 PCM。
speech_end 后 AppCore 取走并提交 AIService。
```

这比实时流式上传更简单，适合当前阶段稳定闭环。

### 11.3 播放保护优先于打断

当前先保证“不把 AI 自己的声音当成用户输入”。

```text
打断能力以后再做，避免过早引入复杂抢占。
```

## 12. 当前可验证点

没有专业音频分析工具时，SRService 层可以直接验证真实功能：

```text
1. sr_service_start() 返回 ESP_OK。
2. AudioService input_active=true，SRService 内部持有 input_token。
3. snapshot.wake_ready / vad_ready 符合配置。
4. 说唤醒词后收到 WAKE_WORD。
5. AI LISTENING 状态下说话能收到 SPEECH_START。
6. 停止说话后能收到 SPEECH_END。
7. take_turn_audio() 返回非空 PCM 和合理 duration。
8. 超过最大录音时长能收到 TIMEOUT。
9. AI 播放期间 playback_guard 生效，不产生误 turn。
10. pause 后不产生 wake/VAD 业务事件，resume 后恢复。
```

建议 smoke marker：

```text
TEST_SR_SERVICE_START: PASS
TEST_SR_WAKE: PASS
TEST_SR_SPEECH_START: PASS
TEST_SR_SPEECH_END: PASS bytes=.. duration=..
TEST_SR_PLAYBACK_GUARD: PASS
TEST_SR_SERVICE: PASS
```

如果当前固件未启用 ESP-SR 模型或 model partition 缺失，则应判定：

```text
SR smoke: FAIL model unavailable
```

除非测试目标明确是无 SR 构建。

## 13. 当前代码下的注意点

1. SRService 依赖 AudioService 已初始化且音频输入硬件可用。
2. SRService 当前输入固定围绕 16k/4-channel TDM/16-bit 设计，输出给云端的是 AFE 处理后的 16k/mono/16-bit PCM。
3. `should_use_interrupt_path_locked()` 当前返回 false，说明 SR 层打断路径尚未启用。
4. turn PCM 通过 take/release 管理生命周期，调用方必须释放。
5. AI 状态对 SR 是否提交 turn 很关键，AppCore 需要及时调用 `sr_service_set_ai_state()`。
6. 播放状态对误触发保护很关键，AI 播放开始/结束要及时调用 `sr_service_set_playback_active()`。
7. SRService 的 helper/backend 当前都在 `sr_service.c` 内，文档只要求理解主接口和任务模型即可。

## 14. 推荐后续补充

短期建议：

```text
1. 增加 SRService smoke 测试入口，覆盖 wake、speech_start、speech_end、take_turn_audio。
2. Info 页面展示 SR state、wake_ready、vad_ready、speech_active、playback_guard、rms、peak。
3. 完整 App smoke 中验证 wake -> AI activate -> speech turn -> cloud reply。
```

如果要进一步增强健壮性：

```text
1. 在产品确认后再打开 interrupt/barge-in 路径。
2. 对 model partition 缺失给出更明确的错误展示。
3. 如果未来改成流式上传，再把 turn buffer 模型升级为 streaming chunk 模型。
```
