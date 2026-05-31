# SRService 模块说明

## 1. 一句话定位

`SRService` 是设备侧 WakeNet + AFE VAD-gated PCM source。它负责打开麦克风输入、驱动 ESP-SR AFE、检测唤醒词，并在唤醒后只把 VAD 判定为 speech 的 AFE 单通道 PCM 写入调用方提供的 `sr_ringbuf`。

当前 VAD 上传门控使用 ESP-SR VAD：`VAD_MODE_0`，speech 最小 `100ms`，silence/noise 最小 `800ms`；`VAD_SPEECH` 直接上传，`VAD_SILENCE` 只在上传已开始且 RMS EMA 仍高时桥接短暂停顿，桥接区间为 `200ms-800ms`。

当前主链路：

```text
AudioService input
  -> sr_feed_task
  -> ESP-SR AFE
  -> sr_detect_task
  -> WakeNet event
  -> after wake + VAD/RMS gated upload: shared audio_tx_ringbuf
  -> upper session/network consumer
```

SRService 不负责：

- 不创建 AI Session，不生成 `session_id / turn_id / trace_id`。
- 不做本地 VAD turn capture，不产生 speech start/end/timeout 分段事件；VAD 只作为上传门控。
- 不发送 `wake_start`，不操作 WebSocket。
- 不判断 stop intent，不做播放打断。
- 不操作 UI，不理解 BOOT/KEY 产品语义。
- 不控制 `AudioService` output，不处理 TTS 播放。

## 2. 文件边界

```text
components/service/include/sr_service.h
components/service/src/sr/sr_service.c
components/service/src/sr/test/
```

| 文件 | 职责 |
| --- | --- |
| `sr_service.h` | 对外 API、状态、事件、配置和 snapshot；这是唯一 public Interface。 |
| `sr_service.c` | SRService 的完整 Implementation：public API、WakeNet/streaming 状态、shared ringbuf 写入、ESP-SR backend、feed/detect task、AudioService input 和低层诊断辅助。 |
| `test/` | SR 模块测试计划、设备侧测试入口和 PC 侧测试脚本 |

公共边界只有 `components/service/include/sr_service.h`。App 不应包含或消费 SRService 的内部实现。`sr_service.c` 内部按阅读重要性组织：public API 和 WakeNet/PCM 主流程在前，ESP-SR task/backend 居中，锁、时间、音量/trace 等低层辅助方法在后。

## 3. Public API

### `sr_service_start()`

```c
esp_err_t sr_service_start(const sr_service_config_t *config,
                           sr_service_event_cb_t cb,
                           void *cb_ctx);
```

启动 SRService：

1. 解析配置。
2. 保存可选 `audio_tx_ringbuf`。
3. 通过 `AudioService` 获取 input token。
4. 初始化 ESP-SR model、AFE、WakeNet。
5. 创建 `sr_feed_task` 和 `sr_detect_task`。

`cb` 是唯一事件输出口，回调内必须轻量，不能做网络、播放或长耗时逻辑。

### `sr_service_set_active()`

```c
esp_err_t sr_service_set_active(bool active);
```

SR 运行门控，不表示 AI 会话状态。

```text
active=false:
  feed/detect task 等待 notify
  关闭内部 stream gate
  清 shared audio_tx_ringbuf
  state -> PAUSED
  不释放模型、AFE、AudioService input

active=true:
  state -> LISTENING
  标记恢复时 reset AFE buffer
  notify feed/detect task 继续运行
```

### `sr_service_get_snapshot()`

```c
sr_service_snapshot_t sr_service_get_snapshot(void);
```

返回诊断快照，包含 SR 状态、WakeNet ready、active、last wake、last error、RMS、peak。snapshot 不包含 AI 状态、播放状态或 cloud 状态。

## 4. 事件语义

| 事件 | 当前含义 |
| --- | --- |
| `SR_SERVICE_EVENT_WAKE_WORD` | WakeNet 检测到唤醒词。 |
| `SR_SERVICE_EVENT_ERROR` | 启动、AudioService input read、buffer 或内部状态出现 fatal 错误。 |

SRService 不再产生 `SPEECH_START / SPEECH_END / TIMEOUT / INTERRUPT`。业务分段、endpointing、`asr_finish` 和 stop intent 由更上层链路处理；设备侧只提供 WakeNet 和 VAD-gated AFE mono PCM source。

## 5. 以 `sr_feed_task` / `sr_detect_task` 为主线的业务逻辑

SRService 的运行时核心由两个 FreeRTOS task 组成：

```text
sr_feed_task
  - 上游：AudioService input token
  - 下游：ESP-SR AFE feed buffer
  - 职责：持续读取 ES7210 TDM raw PCM，并喂给 AFE

sr_detect_task
  - 上游：ESP-SR AFE fetch result
  - 下游：WakeNet event + shared audio_tx_ringbuf
  - 职责：从 AFE 拉取 mono PCM，检测 WakeNet，唤醒后按 VAD_SPEECH 和 RMS EMA 桥接策略写上行 PCM
```

两条 task 共享同一个运行门控：

```text
sr_service_set_active(false)
  -> sr_enter_paused_locked()
  -> run_state = SR_RUN_PAUSED
  -> reset shared audio_tx_ringbuf
  -> feed/detect task 在 sr_wait_until_enabled() 阻塞

sr_service_set_active(true)
  -> sr_enter_listening_locked()
  -> run_state = SR_RUN_LISTENING
  -> reset shared audio_tx_ringbuf
  -> reset_afe_on_next_listen = true
  -> notify feed/detect task
```

### 5.1 `sr_feed_task`：采集 raw TDM 并喂给 AFE

主流程：

```text
while !stop_requested:
  sr_wait_until_enabled()
    -> run_state 必须是 LISTENING 或 STREAMING
    -> 否则等待 task notify

  audio_service_read_input(input_token, feed_buf, feed_bytes, READ_TIMEOUT)
    -> 读取 ES7210 TDM raw PCM
    -> feed_buf shape 来自 AFE get_feed_chunksize/get_feed_channel_num

  read_ret < 0:
    -> sr_backend_report_error(ESP_FAIL)
    -> run_state = SR_RUN_ERROR
    -> stop_requested = true
    -> emit SR_SERVICE_EVENT_ERROR
    -> task 退出

  read_ret != feed_bytes:
    -> 当前 frame 不完整，丢弃并继续下一轮

  !sr_service_enabled():
    -> active 状态可能在读取期间被关闭，丢弃本轮并继续

  log_tdm_trace_if_needed(feed_buf, feed_bytes)
    -> 只在 AudioService output active 时限频打印 TDM slot RMS/peak
    -> 用于调试回声/播放串扰，不参与业务判定

  afe_handle->feed(afe_data, feed_buf)
    -> 把 raw TDM PCM 推入 ESP-SR AFE
    -> feed_ret <= 0 只 warning，不升级 fatal
```

相关方法：

| 方法 | 作用 | 行为要点 |
| --- | --- | --- |
| `sr_wait_until_enabled()` | task 运行门控 | 只有 `SR_RUN_LISTENING / SR_RUN_STREAMING` 且未 stop 时返回；否则阻塞等 notify。 |
| `sr_service_enabled()` | 查询运行状态 | 加锁读取 `run_state` 和 `stop_requested`，避免 pause/stop 期间继续处理旧 frame。 |
| `audio_service_read_input()` | 读取麦克风输入 | input token 由 `start_audio_input_if_needed_locked()` 获取；SRService 不直接操作 I2S/codec。 |
| `log_tdm_trace_if_needed()` | raw TDM 诊断 | 统计 4 个 TDM slot 的 RMS/peak，帮助判断 AEC/播放串扰。 |
| `sr_backend_report_error()` | fatal 错误收口 | read input 失败时进入 ERROR，触发 `SR_SERVICE_EVENT_ERROR`，并要求 backend 停止。 |

关键规则：

- feed 输入是 ES7210 TDM 多 slot PCM，当前 AFE 输入格式为 `MRMN`。
- `sr_feed_task` 不检测 WakeNet，不写 `audio_tx_ringbuf`，不理解 session/turn/WebSocket。
- `audio_service_read_input()` 返回负值视为 fatal；`afe_handle->feed()` 返回 `<= 0` 当前视为可恢复 warning。
- active 被关闭时，即使刚读到 raw PCM，也不会继续 feed AFE。

### 5.2 `sr_detect_task`：拉取 AFE mono PCM、处理 WakeNet、写 shared ringbuf

主流程：

```text
while !stop_requested:
  sr_wait_until_enabled()
    -> run_state 必须是 LISTENING 或 STREAMING

  sr_reset_afe_on_next_listen_if_needed()
    -> active=true 恢复后 reset AFE buffer
    -> 避免 pause 前残留音频影响后续 WakeNet / PCM 输出

  afe_handle->fetch_with_delay(...)
    -> 优先使用 fetch_with_delay
    -> 否则使用 fetch
    -> 输出 afe_fetch_result_t

  !sr_service_enabled():
    -> active 状态可能在 fetch 期间被关闭，丢弃本轮

  res == NULL 或 res->ret_value != ESP_OK:
    -> warning / delay / continue
    -> 当前不升级 fatal

  has_output_pcm = res->data != NULL && res->data_size > 0

  sr_lock()
    wake_emitted = sr_process_afe_result_locked(res)
  sr_unlock()

  if has_output_pcm:
    log_afe_trace_if_needed(res->data, res->data_size)

  if wake_emitted:
    emit_event(SR_SERVICE_EVENT_WAKE_WORD)
```

相关方法：

| 方法 | 作用 | 行为要点 |
| --- | --- | --- |
| `sr_reset_afe_on_next_listen_if_needed()` | 恢复监听时清 AFE buffer | 由 `sr_enter_listening_locked()` 设置 flag；在 detect task 中锁外调用 AFE reset。 |
| `sr_process_afe_result_locked()` | 处理 AFE fetch result | 在同一锁内完成 WakeNet 状态迁移、RMS/peak 更新和 VAD-gated streaming PCM 写入。 |
| `sr_enter_streaming_locked()` | WakeNet 命中收口 | 只允许从 `SR_RUN_LISTENING` 进入 `SR_RUN_STREAMING`；做 200ms wake 去重；reset shared ringbuf。 |
| `update_levels_locked()` | 更新诊断音量 | 基于 AFE mono PCM 计算 RMS/peak，供 Info 页 Mic 诊断。 |
| `sr_stream_write_locked()` | 写 shared `audio_tx_ringbuf` | 只在 `SR_RUN_STREAMING` 且 VAD/RMS gate 允许时写；空间不足时整帧丢弃，不阻塞 detect task。 |
| `log_afe_trace_if_needed()` | AFE mono PCM 诊断 | 限频打印 RMS/peak/bytes，用于观察 AFE 后输出。 |
| `emit_event()` | 事件输出 | 在锁外调用 callback，避免 callback 反向调用 SRService 导致锁问题。 |

### 5.3 `sr_process_afe_result_locked()`：WakeNet 与 VAD-gated PCM 写入的核心分叉

`sr_process_afe_result_locked()` 是 detect 主线里最重要的业务分叉点：

```text
输入：afe_fetch_result_t res

if enable_wake_word && res->wakeup_state == WAKENET_DETECTED:
  wake_emitted = sr_enter_streaming_locked(sr_now_ms())

if res->data 有 AFE mono PCM:
  update_levels_locked(res->data, res->data_size)

  if run_state == SR_RUN_STREAMING and vad_rms_gate_allows_upload:
    sr_stream_write_locked(res->data, res->data_size)

return wake_emitted
```

它保护了两个核心语义：

1. **唤醒前只检测，不上传音频**

```text
SR_RUN_LISTENING
  -> update RMS/peak
  -> 不写 audio_tx_ringbuf
```

2. **唤醒后只输出 VAD/RMS gate 允许的 AFE 后 mono PCM**

```text
WAKENET_DETECTED
  -> sr_enter_streaming_locked()
  -> run_state = SR_RUN_STREAMING
  -> reset shared audio_tx_ringbuf
  -> 后续 VAD_SPEECH 直接写入 audio_tx_ringbuf
  -> VAD_SILENCE 仅在上传已开始、RMS EMA 未衰减到阈值且未超过 800ms 时继续桥接
```

注意：如果 WakeNet 命中和 AFE PCM 出现在同一个 fetch result 中，当前处理顺序会先进入 `SR_RUN_STREAMING`，但仍只有该 result 被 VAD/RMS gate 允许时才写入。这样上层拿到的是 WakeNet 后、设备本地上传门控后的 AFE 输出，而不是 raw TDM。

### 5.4 shared `audio_tx_ringbuf` 写入策略

`sr_stream_write_locked()` 负责把 AFE mono PCM 写给上层网络/session consumer：

```text
if audio_tx_ringbuf == NULL:
  return

if available < frame_bytes:
  ringbuf_dropped_bytes += frame_bytes
  log_ringbuf_drop_locked()
  return

written = rb_write(..., timeout=0)
if written != frame_bytes:
  ringbuf_dropped_bytes += frame_bytes
  log_ringbuf_drop_locked()
```

关键规则：

- 写入内容是 AFE 后输出：`pcm_s16le / 16000Hz / mono / 16-bit`。
- `VAD_SPEECH` 一定写入；`VAD_SILENCE` 只用于桥接句中短暂停顿，RMS EMA 低于阈值或超过 800ms 后不写入、不上传、不发送显式 audio end/commit。
- 不写 ES7210 raw TDM input。
- 保持 PCM frame 原子性：空间不足时整帧丢弃，避免上层读到半帧。
- `rb_write(..., timeout=0)`，detect task 不因上层消费者背压而阻塞。
- drop log 限频，避免 ringbuf 满时刷屏。

### 5.5 task 生命周期与停止顺序

启动：

```text
sr_service_start()
  -> start_audio_input_if_needed_locked()
  -> sr_backend_init_locked()
      -> esp_srmodel_init()
      -> afe_config_init/check()
      -> afe_handle/create_from_config()
      -> allocate feed_buf
  -> sr_backend_start_tasks_locked()
      -> create sr_feed_task
      -> create sr_detect_task
  -> active 时 sr_notify_tasks()
```

停止：

```text
sr_service_stop()
  -> sr_backend_request_stop_locked()
      -> stop_requested = true
      -> notify feed/detect task
  -> unlock
  -> sr_backend_wait_stopped()
      -> 等 feed_task / detect_task 自行置 NULL
  -> relock
  -> sr_backend_deinit_locked()
  -> stop_audio_input_if_needed()
  -> free_buffers()
  -> run_state = SR_RUN_STOPPED
```

关键规则：

- 等待 task 退出时不能持锁，避免 task 退出路径需要锁而死锁。
- `feed_task` / `detect_task` 退出前会把自己的 task handle 置为 `NULL`。
- stop 不销毁调用方创建的 shared `audio_tx_ringbuf`，只 reset/停止写入。

### 5.6 错误处理边界

当前 fatal / non-fatal 策略：

| 场景 | 当前策略 | 原因 |
| --- | --- | --- |
| `audio_service_read_input()` 返回负值 | fatal，进入 ERROR 并发 `SR_SERVICE_EVENT_ERROR` | input 链路不可用，feed task 无法继续。 |
| AFE init/model/config 失败 | fatal，`sr_service_start()` 返回错误并发 ERROR | SR backend 未建立，WakeNet 不可用。 |
| task 创建失败 | fatal，停止已启动 task 并清理 backend/input/buffer | 双 task 不完整时 SRService 不应半启动。 |
| `afe_handle->feed()` 返回 `<= 0` | warning，继续运行 | 当前按可恢复 AFE feed 问题处理。 |
| `fetch` 返回 NULL 或 `ret_value != ESP_OK` | warning/delay/continue | 当前按可恢复 AFE fetch 问题处理。 |
| `audio_tx_ringbuf` 满 | 丢当前 PCM frame，限频日志 | 上层背压不应阻塞 detect task。 |

如果未来要把连续 AFE feed/fetch 失败升级为 fatal，需要先定义明确阈值、状态收口和测试用例；不要在 task 中零散加计数器。

## 6. WakeNet 与 shared ringbuf 策略

WakeNet：

- 只在 `active=true` 时生效。
- 200ms 内重复 wake 会被丢弃，避免重复触发 wake 事件。
- 命中后由 `sr_enter_streaming_locked()` 统一更新 `last_wake_ms / run_state` 并 reset shared ringbuf。
- `active=false` 和 stop 会进入 `SR_RUN_PAUSED / SR_RUN_STOPPED`，同时 reset shared ringbuf。

Shared ringbuf：

- 由调用方创建和销毁，SRService 只保存 handle。
- 写入端是 `sr_detect_task`，读取端由上层组合模块持有。
- 只保存 AFE 后 mono PCM，不保存 ES7210 raw TDM。
- 唤醒时 reset ringbuf，避免旧音频混入新上行窗口。
- 写满时丢当前帧并限频打印日志，避免上层消费者背压阻塞 detect task。

## 7. 与上层链路的边界

```text
SRService
  -> emits WAKE_WORD
  -> writes VAD/RMS gated AFE mono PCM into shared audio_tx_ringbuf after wake

Upper session/network flow
  -> consumes WAKE_WORD
  -> sends wake_start / owns session and pipeline reset policy
  -> owns session, turn, WebSocket, TTS and Footer policy
```

SRService 不知道 session、turn、WebSocket、TTS 或 Footer。

播放中说“停下 / 别说了”等 stop intent 时，当前主路径依赖云端流式 ASR 判断；SRService 不用本地 VAD 触发取消。

## 8. 验证点

- active=true 后 WakeNet 能产生 `SR_SERVICE_EVENT_WAKE_WORD`。
- WakeNet 前 shared `audio_tx_ringbuf` 不应写入 AFE PCM。
- WakeNet 后只有 VAD/RMS gate 允许的 PCM 会写入 shared `audio_tx_ringbuf`。
- ringbuf 满时只丢当前帧并记录日志，不阻塞 feed/detect task。
- active=false 后 stream gate 关闭，shared ringbuf 被清空，后续重新 active 会 reset AFE buffer。
- Info 页 Mic RMS/peak 能反映输入变化。

## 9. 维护注意事项

- 不要把 turn capture、pre-roll、barge-in 或显式 commit 逻辑零散加回 SRService；这些会显著扩大 SR public interface 和上层状态机复杂度。
- 如果后续 ASR 频繁缺字，可以在 `VAD_SPEECH` 状态切换时评估补发 `vad_cache`，并补齐对应 L0/L1/L3 测试。
- SRService 的模块深度来自“隐藏 AudioService input + ESP-SR task 细节”，对外只暴露 wake event、运行门控和 shared ringbuf 写入能力。
