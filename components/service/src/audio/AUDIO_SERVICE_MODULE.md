# AudioService 模块说明

## 1. 模块定位

AudioService 负责把板上的音频输入/输出链路包装成一个稳定的音频资源租约 Service。

它不要求 App、AIService 或 SRService 直接理解 ES7210、ES8311、I2S、I2C、PA、codec open/close、输入输出并发等底层细节。上层只需要：

```text
1. 初始化 AudioService。
2. start_input/start_output 申请输入或输出租约，拿到 token。
3. read/write 时携带 token 读写 PCM。
4. stop_input/stop_output 时携带 token 释放对应方向，释放成功后 token 归 0。
5. 通过 snapshot 查看当前音频状态、活跃方向、音量和输入电平。
```

当前链路是：

```text
SRService / AIService / Test
  -> audio_service_start_input()/start_output() 获取 token
  -> audio_service_read_input()/write_output() 携带 token
  -> audio_codec input/output
  -> audio_codec_board
  -> BSP I2C/I2S resource
  -> ES7210 ADC / ES8311 DAC / PA
```

AudioService 的边界：

```text
AudioService 负责：
  - 初始化音频硬件 backend。
  - 管理 input/output 资源租约 token。
  - 串行化 input open/read/close/reset。
  - 串行化 output open/write/close/reset。
  - 维护 audio_snapshot_t。
  - 统计输入/输出字节数、输入 RMS/peak。
  - 检查 full-duplex 格式是否一致。

AudioService 不负责：
  - 理解调用方是 SR、AI、APP 还是 TEST。
  - 识别唤醒词或 VAD。
  - 决定 AI 什么时候录音。
  - 决定 TTS 播放什么内容。
  - 云端协议和 WebSocket。
  - UI 展示。
```

核心设计变化：

```text
旧模型：AudioService 暴露业务 owner enum，如 SR/AI/TEST。
新模型：AudioService 只暴露资源 token，调用方身份留在各自业务模块内部。
```

## 2. 文件结构

```text
components/service/include/audio_service.h
components/service/src/audio/audio_service.c
components/service/src/audio/audio_codec.h
components/service/src/audio/audio_codec.c
components/service/src/audio/audio_codec_board.h
components/service/src/audio/audio_codec_board.c
```

职责划分：

| 文件 | 作用 |
| --- | --- |
| `audio_service.h` | 对外公开 AudioService API、状态、事件、token、输入/输出 config、snapshot。 |
| `audio_service.c` | AudioService 主逻辑：初始化、token 租约、输入/输出 start/read/write/stop、snapshot。 |
| `audio_codec.h` | audio codec backend 的内部接口。 |
| `audio_codec.c` | 基于 esp_codec_dev 的输入/输出打开、关闭、读写、音量控制。 |
| `audio_codec_board.h` | audio board backend 的内部接口和 board codec config。 |
| `audio_codec_board.c` | ES7210/ES8311/PA/I2C/I2S 资源挂载和释放逻辑。 |

## 2.1 配置来源

AudioService 当前同时使用 BSP board config 和 Service config：

```text
BSP board config：
  - PA enable GPIO
  - I2S MCLK 是否存在
  - I2C bus 参数
  - I2S bus resource

Service config：
  - SERVICE_AUDIO_ES8311_ADDR
  - SERVICE_AUDIO_ES7210_ADDR
```

也就是说：

```text
BSP 继续只提供板级 I2C/I2S/GPIO resource 和板级布线信息。
ES8311/ES7210 这些 codec 芯片能力由 AudioService/audio_codec_board 挂载和管理。
```

## 3. 对外接口

### 3.1 `audio_service_init()`

```c
esp_err_t audio_service_init(void);
```

作用：

```text
初始化 AudioService 和内部锁状态。
```

内部主要步骤：

```text
1. 如果已经初始化过，直接返回 ESP_OK。
2. 创建 snapshot lock。
3. 创建 input I/O lock。
4. 创建 output I/O lock。
5. 初始化 input/output link 状态。
6. 初始化 token generation、snapshot/state/volume。
7. 标记 initialized=true。
```

重要逻辑：

```text
AudioService 初始化只准备音频 Service 状态，不代表输入或输出已经打开。
```

失败分支：

```text
mutex 创建失败 -> ESP_ERR_NO_MEM
```

### 3.2 `audio_service_reset()`

```c
esp_err_t audio_service_reset(void);
```

作用：

```text
重置 AudioService，关闭当前输入/输出链路并清理状态。
```

重要逻辑：

```text
reset 会串行化 close 操作，避免 read/write 正在阻塞时底层句柄被并发关闭。
reset 会让当前 input/output token 失效。
```

典型用途：

```text
1. 音频链路错误恢复。
2. 测试前清理状态。
3. App 进入某些需要释放音频资源的模式。
```

### 3.3 `audio_service_get_snapshot()`

```c
void audio_service_get_snapshot(audio_snapshot_t *out);
```

作用：

```text
读取当前音频快照。
```

特点：

```text
1. 线程安全：内部用 mutex 保护 snapshot。
2. 只拷贝当前状态，不触发硬件操作。
3. out 为 NULL 时直接返回。
```

### 3.4 状态查询接口

```c
bool audio_service_is_input_active(void);
bool audio_service_is_output_active(void);
bool audio_service_is_full_duplex(void);
bool audio_service_is_busy(void);
```

作用：

```text
快速判断当前音频输入/输出是否处于打开状态。
```

返回语义：

| 接口 | 返回 true 条件 |
| --- | --- |
| `is_input_active` | 当前 input link 已打开。 |
| `is_output_active` | 当前 output link 已打开。 |
| `is_full_duplex` | input 和 output 都已打开。 |
| `is_busy` | input 或 output 任一方向已打开。 |

主要用途：

```text
SRService 判断麦克风输入是否活跃。
AIService 判断输出播放是否活跃。
Info 页面展示音频状态。
```

### 3.5 `audio_service_start_input()`

```c
esp_err_t audio_service_start_input(const audio_input_config_t *config,
                                    audio_input_token_t *out_token);
```

作用：

```text
按指定音频格式打开麦克风输入链路，并返回本次输入租约 token。
```

入参重点：

| 字段 | 说明 |
| --- | --- |
| `sample_rate_hz` | 采样率，0 使用默认值。 |
| `channel_count` | 通道数，0 使用默认值。 |
| `bits_per_sample` | 位宽，0 使用默认值。 |
| `frame_samples` | 推荐读取帧大小，0 使用默认值。 |
| `mic_select` | ES7210 麦克风选择，0 使用默认值。 |
| `mic_gain_db` | 麦克风增益，<=0 使用默认值。 |
| `out_token` | 输出 token，成功后非 0。 |

内部主要步骤：

```text
1. 检查 initialized、config、out_token。
2. 先把 *out_token 置为 AUDIO_SERVICE_TOKEN_NONE。
3. 获取 input I/O lock，避免与 read/close 并发。
4. 如果 input 已打开，返回 ESP_ERR_INVALID_STATE。
5. 如果 output 已打开，要求 input 格式与当前 output 格式一致。
6. 调用 audio_codec_input_open()。
7. 生成新的 input token。
8. 更新 input state、snapshot 和统计字段。
9. 将 token 写给调用方。
```

重要逻辑：

```text
同一时间麦克风只有一个有效 input token。
AudioService 不关心 token 持有者是谁，只校验 token 是否匹配当前租约。
```

full-duplex 分支：

```text
output 已经打开时，再打开 input：
  - sample_rate/channel/bits 必须一致。
  - 一致才允许进入 FULL_DUPLEX。
  - 不一致返回 ESP_ERR_INVALID_ARG。
```

### 3.6 `audio_service_read_input()`

```c
int audio_service_read_input(audio_input_token_t token,
                             void *buffer,
                             size_t size,
                             uint32_t timeout_ms);
```

作用：

```text
用 input token 从当前输入链路读取 PCM 数据。
```

返回语义：

```text
>= 0：读取到的字节数。
< 0 ：读取失败。
```

内部主要步骤：

```text
1. 检查 token 非 0、buffer/size 有效。
2. 获取 input I/O lock。
3. 检查 input link 已打开且 token 匹配。
4. 调用 audio_codec_input_read()，这是可能阻塞的操作。
5. 成功后更新 input_bytes、RMS、peak。
6. 失败后关闭 input，清理 token，标记 INPUT_FAILED / ERROR。
7. 释放 input I/O lock。
```

重要逻辑：

```text
阻塞式 codec read 不持有 snapshot lock。
read 必须携带当前有效 input token，避免非持有者读走 PCM。
```

### 3.7 `audio_service_stop_input()`

```c
esp_err_t audio_service_stop_input(audio_input_token_t *token);
```

作用：

```text
用 input token 关闭麦克风输入链路。
```

重要逻辑：

```text
1. token 指针不能为空，*token 不能为 0。
2. 只有 token 匹配当前 input 租约时才能关闭 input。
3. token 不匹配时返回 ESP_ERR_INVALID_STATE。
4. 如果 input 已不在打开状态，调用方 token 会被置 0。
5. 关闭成功或关闭失败进入 ERROR 后，调用方 token 都会被置 0。
6. 关闭后根据 output 是否仍打开更新 state。
```

### 3.8 `audio_service_start_output()`

```c
esp_err_t audio_service_start_output(const audio_output_config_t *config,
                                     audio_output_token_t *out_token);
```

作用：

```text
按指定音频格式打开扬声器输出链路，并返回本次输出租约 token。
```

入参重点：

| 字段 | 说明 |
| --- | --- |
| `sample_rate_hz` | 采样率，0 使用默认值。 |
| `channel_count` | 通道数，0 使用默认值。 |
| `bits_per_sample` | 位宽，0 使用默认值。 |
| `volume` | 播放音量，<0 使用默认值，>100 钳制为 100。 |
| `out_token` | 输出 token，成功后非 0。 |

内部主要步骤：

```text
1. 检查 initialized、config、out_token。
2. 先把 *out_token 置为 AUDIO_SERVICE_TOKEN_NONE。
3. 获取 output I/O lock。
4. 如果 output 已打开，返回 ESP_ERR_INVALID_STATE。
5. 如果 input 已打开，要求 output 格式与当前 input 格式一致。
6. 调用 audio_codec_output_open()。
7. 生成新的 output token。
8. 更新 output state、volume、snapshot。
9. 将 token 写给调用方。
```

### 3.9 `audio_service_write_output()`

```c
int audio_service_write_output(audio_output_token_t token,
                               const void *data,
                               size_t size,
                               uint32_t timeout_ms);
```

作用：

```text
用 output token 向当前输出链路写入 PCM 数据。
```

返回语义：

```text
>= 0：写出的字节数。
< 0 ：写入失败。
```

内部主要步骤：

```text
1. 检查 token 非 0、data/size 有效。
2. 获取 output I/O lock。
3. 检查 output link 已打开且 token 匹配。
4. 调用 audio_codec_output_write()，这是可能阻塞的操作。
5. 成功后更新 output_bytes。
6. 失败后关闭 output，清理 token，标记 OUTPUT_FAILED / ERROR。
7. 释放 output I/O lock。
```

### 3.10 `audio_service_stop_output()`

```c
esp_err_t audio_service_stop_output(audio_output_token_t *token);
```

作用：

```text
用 output token 关闭扬声器输出链路。
```

重要逻辑：

```text
1. token 指针不能为空，*token 不能为 0。
2. 只有 token 匹配当前 output 租约时才能关闭 output。
3. token 不匹配时返回 ESP_ERR_INVALID_STATE。
4. 如果 output 已不在打开状态，调用方 token 会被置 0。
5. 关闭成功或关闭失败进入 ERROR 后，调用方 token 都会被置 0。
6. 关闭后根据 input 是否仍打开更新 state。
```

### 3.11 `audio_service_set_volume()`

```c
esp_err_t audio_service_set_volume(audio_output_token_t token, int volume);
```

`audio_service_set_volume()` 会等待当前 output I/O 完成，适合普通音量调整和 ducking 恢复。播放期 KEY 打断不走音量 API；KEY 终止当前 turn 时只清空 TTS 播放 ringbuf，并依赖 Session 的 `active_turn_id` 门控阻止旧 turn 的后续音频重新进入播放队列。

```c
esp_err_t audio_service_try_set_volume(audio_output_token_t token, int volume);
```

`try_set_volume` 在 output 写入锁忙时立即返回 `ESP_ERR_TIMEOUT`，只适合“尽力调音量”场景，不能作为 KEY 本地打断的必要步骤。

作用：

```text
用 output token 设置当前输出音量，并更新 snapshot.volume。
```

重要逻辑：

```text
1. token 必须匹配当前 output 租约。
2. output 未打开或 token 不匹配时返回 ESP_ERR_INVALID_STATE。
3. 音量 <0 使用默认值，>100 钳制为 100。
4. 底层设置失败时 output 进入 ERROR，当前 output token 失效。
```

## 4. Snapshot 数据模型

`audio_snapshot_t` 是 AudioService 给上层看的完整状态。

```c
typedef struct {
    audio_state_t state;
    audio_event_t last_event;
    esp_err_t last_error;

    bool input_active;
    bool output_active;

    size_t input_bytes;
    size_t output_bytes;

    uint32_t input_rms;
    int16_t input_peak;

    int volume;
} audio_snapshot_t;
```

字段说明：

| 字段 | 说明 |
| --- | --- |
| `state` | 当前音频状态：IDLE/INPUT/OUTPUT/FULL_DUPLEX/ERROR。 |
| `last_event` | 最近一次音频事件。 |
| `last_error` | 最近一次错误码。 |
| `input_active` | 当前输入链路是否打开。 |
| `output_active` | 当前输出链路是否打开。 |
| `input_bytes` | 累计输入 PCM 字节数。 |
| `output_bytes` | 累计输出 PCM 字节数。 |
| `input_rms` | 最近输入帧 RMS。 |
| `input_peak` | 最近输入帧峰值。 |
| `volume` | 当前输出音量。 |

Snapshot 的意义：

```text
Service 把音频链路状态整理成 App/UI/Info 可直接查看的数据。
Snapshot 不暴露 SR/AI/TEST 等业务 owner，避免 AudioService 反向理解业务身份。
```

## 5. 状态 / token / event 模型

### 5.1 状态枚举

```c
typedef enum {
    AUDIO_STATE_IDLE = 0,
    AUDIO_STATE_INPUT,
    AUDIO_STATE_OUTPUT,
    AUDIO_STATE_FULL_DUPLEX,
    AUDIO_STATE_ERROR,
} audio_state_t;
```

状态含义：

| 状态 | 含义 |
| --- | --- |
| `IDLE` | 输入和输出都未打开。 |
| `INPUT` | 只有输入打开。 |
| `OUTPUT` | 只有输出打开。 |
| `FULL_DUPLEX` | 输入和输出都打开。 |
| `ERROR` | 最近发生音频错误。 |

### 5.2 token 租约

```c
typedef uint32_t audio_input_token_t;
typedef uint32_t audio_output_token_t;

#define AUDIO_SERVICE_TOKEN_NONE 0U
```

含义：

```text
1. 0 表示无效 token。
2. start_input/start_output 成功后生成非 0 token。
3. read/write/stop/set_volume 必须携带对应方向 token。
4. stop 成功后调用方持有的 token 会被置 0。
5. reset 或 I/O 错误会使内部 token 失效。
```

为什么不用 owner enum：

```text
owner enum 是业务身份，属于 SRService/AIService/App/Test 的上下文。
token 是资源租约，只表达“谁持有当前这条音频链路”。
AudioService 作为资源层应管理租约，不应理解业务身份。
```

### 5.3 事件枚举

```c
typedef enum {
    AUDIO_EVENT_NONE = 0,
    AUDIO_EVENT_INPUT_STARTED,
    AUDIO_EVENT_INPUT_STOPPED,
    AUDIO_EVENT_INPUT_FAILED,
    AUDIO_EVENT_OUTPUT_STARTED,
    AUDIO_EVENT_OUTPUT_STOPPED,
    AUDIO_EVENT_OUTPUT_FAILED,
} audio_event_t;
```

事件主要用于 snapshot 记录最近一次变化，不是独立 callback 模型。

## 6. 锁和并发模型

AudioService 当前有三类锁：

```text
s_lock           -> 保护状态、token 和 snapshot。
s_input_io_lock  -> 串行化 input open/read/close/reset。
s_output_io_lock -> 串行化 output open/write/close/reset。
```

重要原则：

```text
阻塞式 codec I/O 不能持有 s_lock。
```

原因：

```text
read/write 可能等待 DMA/I2S/codec，如果持有 snapshot lock，会阻塞其他模块读取音频状态。
```

并发模型：

```text
SRService feed task
  -> audio_service_read_input(input_token)
  -> input_io_lock
  -> 校验 token
  -> codec read

AIService playback
  -> audio_service_write_output(output_token)
  -> output_io_lock
  -> 校验 token
  -> codec write

Info/UI
  -> audio_service_get_snapshot()
  -> s_lock
```

外部“同时拥有和 read/write”会怎样：

```text
1. 同一方向已经 start 后，第二个 start 会返回 ESP_ERR_INVALID_STATE。
2. 没有当前 token 的调用方不能 read/write/stop。
3. read/write 与 stop/reset 通过方向 I/O lock 串行，避免底层 codec 句柄并发关闭。
```

## 7. Full-duplex 格式模型

AudioService 允许输入和输出同时打开，但要求格式一致：

```text
sample_rate_hz 相同
channel_count 相同
bits_per_sample 相同
```

等价逻辑：

```text
format_matches(sample_rate, channels, bits)
  -> 当前 sample_rate/channel/bits 与新方向一致
```

原因：

```text
当前音频底层共享 I2S/codec 时钟和数据链路，输入输出使用不同格式会导致不可预期行为。
```

## 8. Audio codec backend 简述

### 8.1 `audio_codec`

内部接口：

```c
audio_codec_hw_init_once()
audio_codec_hw_deinit_once()
audio_codec_input_open()
audio_codec_input_read()
audio_codec_input_close()
audio_codec_output_open()
audio_codec_output_write()
audio_codec_output_close()
audio_codec_output_set_volume()
```

职责：

```text
封装 esp_codec_dev 的输入/输出设备操作。
```

### 8.2 `audio_codec_board`

职责：

```text
1. 从 BSP 获取共享 I2C bus。
2. 从 BSP 获取共享 I2S bus。
3. 初始化 PA GPIO。
4. 挂载 ES8311 DAC。
5. 挂载 ES7210 ADC。
6. 管理 codec ctrl_if / codec_if / data_if / gpio_if 生命周期。
```

重要逻辑：

```text
MCLK 是板级布线信息，Service 只在挂载 codec 时读取 BSP 配置。
```

## 9. 上层使用顺序

### 9.1 SR 输入典型流程

```text
sr_service_start()
  |
  v
audio_service_start_input(16k/mono/16-bit, &input_token)
  |
  v
sr_feed_task loop
  |
  v
audio_service_read_input(input_token, buffer)
  |
  v
ESP-SR AFE feed / WakeNet
  |
  v
sr_service_stop()
  |
  v
audio_service_stop_input(&input_token)
  |
  v
input_token == 0
```

### 9.2 AI 播放典型流程

```text
AIService receives reply PCM
  |
  v
audio_service_start_output(reply format, &output_token)
  |
  v
audio_service_write_output(output_token, pcm)
  |
  v
audio_service_stop_output(&output_token)
  |
  v
output_token == 0
```

上层不应该：

```text
1. 直接 include audio_codec.h。
2. 直接调用 audio_codec_input_read()。
3. 直接操作 ES7210/ES8311。
4. 不持有 token 就调用 read/write/stop。
5. 把 token 当成业务身份展示到 UI。
```

## 10. 重要设计取舍

### 10.1 AudioService 是资源租约层，不是业务层

AudioService 不知道“为什么录音”或“播放什么”。

```text
SRService 决定录音何时开始/结束。
AIService 决定播放什么 PCM。
AudioService 只保证硬件链路安全可用。
```

### 10.2 输入输出分方向 token

输入和输出 token 分开，允许：

```text
SR 持有输入 token，同时 AI 持有输出 token。
```

但是否允许 full-duplex 还要看格式一致性。

### 10.3 失败时主动关闭链路

read/write/set_volume 失败后，AudioService 会关闭对应方向并标记 ERROR。

这样可以避免：

```text
上层继续向已经异常的底层句柄读写。
```

### 10.4 token 用递增 generation，不用随机数

当前 token 是递增 generation：

```text
1. 设备侧实现简单。
2. 只用于进程内资源租约，不是安全凭证。
3. 0 保留为无效值。
```

## 11. 当前可验证点

没有示波器/逻辑分析器时，AudioService 层可以直接验证真实功能：

```text
1. audio_service_init() 返回 ESP_OK。
2. start_input(&token) 返回 ESP_OK 且 token != 0。
3. read_input(token) 能持续读到 PCM。
4. input_rms/input_peak 在说话或拍麦时有变化。
5. stop_input(&token) 后 token == 0 且 input_active=false。
6. start_output(&token) 返回 ESP_OK 且 token != 0。
7. write_output(token) 能听到声音。
8. set_volume(token) 对音量有影响。
9. stop_output(&token) 后 token == 0 且 output_active=false。
10. token 不匹配时不能 read/write/stop。
11. full-duplex 格式不匹配时会拒绝打开。
```

建议 smoke marker：

```text
TEST_AUDIO_SERVICE_INIT: PASS
TEST_AUDIO_INPUT_START: PASS token=..
TEST_AUDIO_INPUT_READ: PASS rms=.. peak=..
TEST_AUDIO_INPUT_STOP: PASS token=0
TEST_AUDIO_OUTPUT_START: PASS token=..
TEST_AUDIO_OUTPUT_WRITE: PASS
TEST_AUDIO_OUTPUT_STOP: PASS token=0
TEST_AUDIO_SERVICE: PASS
```

## 12. 当前代码下的注意点

1. `audio_service_init()` 只初始化 AudioService 状态和锁，真正 codec 链路由 start_input/start_output 打开。
2. ES8311/ES7210 地址来自 `service_config.h`。
3. AudioService 没有自己的 FreeRTOS task。
4. 阻塞式 read/write 通过方向 I/O lock 串行化，不持有 snapshot lock。
5. 输入 token 和输出 token 分开，但同一方向只能有一个有效 token。
6. full-duplex 要求输入输出格式一致。
7. Snapshot 只暴露 `input_active/output_active`，不暴露业务 owner。
8. `audio_codec_board` 是内部 backend，不应被 App/SR/AI 直接依赖。

## 13. 推荐后续补充

短期建议：

```text
1. 增加 AudioService token smoke，覆盖错误 token read/write/stop。
2. Info 页面展示 state、input_active、output_active、rms、peak、volume、last_error。
3. 如需展示“是谁在录音/播放”，应由 AppCore 结合 SR/AI snapshot 推导，不放进 AudioService。
```

如果要进一步增强健壮性：

```text
1. 如未来需要抢话打断播放，在 AIService/AppCore 层明确抢占策略，再由当前 token holder 释放 output。
2. 如未来需要多种音频格式，统一在 AI/SR 配置层收敛，而不是让 AudioService 自动转换。
3. 如未来需要低功耗，再增加 deinit 或硬件 suspend。
```
