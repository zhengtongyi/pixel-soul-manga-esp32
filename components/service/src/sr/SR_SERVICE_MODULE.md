# SRService 模块说明

## 1. 一句话定位

`SRService` 是设备侧 WakeNet + AFE mono PCM stream source。它负责打开麦克风输入、驱动 ESP-SR AFE、检测唤醒词，并把 AFE 后的单通道 PCM 放入 stream ringbuf，供 `AIService` 在 input audio gate 打开后上传到 cloud。

当前主链路：

```text
AudioService input
  -> sr_feed_task
  -> ESP-SR AFE
  -> sr_detect_task
  -> WakeNet event + AFE mono PCM stream ringbuf
  -> AIService sr_service_stream_read()
```

SRService 不负责：

- 不创建 AI Session，不生成 `session_id / turn_id / trace_id`。
- 不做本地 VAD turn capture，不产生 speech start/end/timeout 分段事件。
- 不发送 `wake_start`，不操作 WebSocket。
- 不判断 stop intent，不做播放打断。
- 不操作 UI，不理解 BOOT/KEY 产品语义。
- 不控制 `AudioService` output，不处理 TTS 播放。

## 2. 文件边界

```text
components/service/include/sr_service.h
components/service/src/sr/sr_service.c
components/service/src/sr/sr_service_helpers.c
components/service/src/sr/sr_service_internal.h
```

| 文件 | 职责 |
| --- | --- |
| `sr_service.h` | 对外 API、状态、事件、配置和 snapshot |
| `sr_service.c` | public API、ESP-SR backend、feed/detect task、WakeNet 状态机 |
| `sr_service_helpers.c` | 私有辅助：锁、时间、buffer/ringbuf、音量统计、AudioService input 封装 |
| `sr_service_internal.h` | `src/sr` 内部共享结构和 helper 原型，不属于 public API |

公共边界只有 `components/service/include/sr_service.h`。App 不应包含或消费 SRService；SR 事件由 AIService 统一消费。

## 3. Public API

### `sr_service_start()`

```c
esp_err_t sr_service_start(const sr_service_config_t *config,
                           sr_service_event_cb_t cb,
                           void *cb_ctx);
```

启动 SRService：

1. 解析配置。
2. 分配 stream ringbuf。
3. 通过 `AudioService` 获取 input token。
4. 初始化 ESP-SR model、AFE、WakeNet。
5. 创建 `sr_feed_task` 和 `sr_detect_task`。

`cb` 是唯一事件输出口，回调内必须轻量，不能做网络、播放或长耗时逻辑。

### `sr_service_set_active()`

```c
esp_err_t sr_service_set_active(bool active);
```

唯一运行门控。产品主链路里，BOOT 长按进入/退出 AI 模式最终只切这个 active 状态，不反复 start/stop SR。

```text
active=false:
  feed/detect task 等待 notify
  清 stream ringbuf
  state -> PAUSED
  不释放模型、AFE、AudioService input

active=true:
  state -> LISTENING
  标记恢复时 reset AFE buffer
  notify feed/detect task 继续运行
```

### `sr_service_stream_read()`

```c
esp_err_t sr_service_stream_read(void *dst, size_t dst_size, size_t *out_size);
```

读取 AFE fetch 后的 mono PCM，用于流式 ASR 上行。格式固定为：

```text
pcm_s16le / 16000Hz / mono / 16-bit
```

ringbuf 没有数据时返回 `ESP_OK` 且 `out_size=0`。ringbuf 满时丢旧帧，不阻塞 detect task，优先保证低延迟。

### `sr_service_stream_reset()`

```c
esp_err_t sr_service_stream_reset(void);
```

清空 stream ringbuf。AIService 在 `wake_start` 成功、打开 input audio gate 前调用它，避免 WakeNet 前后的旧 PCM 混入新上行窗口。

### `sr_service_get_snapshot()`

```c
sr_service_snapshot_t sr_service_get_snapshot(void);
```

返回诊断快照，包含 SR 状态、WakeNet ready、active、last wake、last error、RMS、peak。snapshot 不包含 AI 状态、播放状态或 cloud 状态。

## 4. 事件语义

| 事件 | 当前含义 |
| --- | --- |
| `SR_SERVICE_EVENT_WAKE_WORD` | WakeNet 检测到唤醒词。AIService 可据此发送 `wake_start` 并打开音频 gate。 |
| `SR_SERVICE_EVENT_ERROR` | 启动、AudioService input read、buffer 或内部状态出现 fatal 错误。 |

SRService 不再产生 `SPEECH_START / SPEECH_END / TIMEOUT / INTERRUPT`。业务分段、endpointing 和 stop intent 由 cloud 侧处理；设备侧只响应 cloud 下发的 turn/session/control 结果。

## 5. 核心任务逻辑

### 5.1 `sr_feed_task`

```text
wait active
  -> audio_service_read_input(input_token)
  -> 可选打印 TDM trace
  -> afe_handle->feed(afe_data, feed_buf)
```

关键规则：

- `active=false` 时任务阻塞等待 notify，不占用持续处理链路。
- input 由 `AudioService` token 管理，SRService 不直接操作 I2S/codec。
- feed 输入是 ES7210 TDM 多 slot PCM，当前 AFE 输入格式为 `MRMN`。
- `audio_service_read_input()` 返回负值时视为 fatal：记录错误、停止 SR backend，并发出 `SR_SERVICE_EVENT_ERROR`。
- `afe_handle->feed()` 返回 `<= 0` 时当前按可恢复问题处理：记录 warning，继续运行。

### 5.2 `sr_detect_task`

```text
wait active
  -> resume 时 reset AFE buffer
  -> afe_handle->fetch(...)
  -> WakeNet detected ? emit WAKE_WORD
  -> res->data 写 stream ringbuf
  -> 更新 RMS/peak 诊断
```

关键规则：

- `res->wakeup_state == WAKENET_DETECTED` 时进入 wake 去重判断。
- `res->data` 是 AFE 后输出，写入 stream ringbuf 给 AIService TX worker。
- `RMS/peak` 只用于 Info 页 Mic 诊断，不参与本地 VAD 判定。
- detect task 不做 cloud 协议、不创建 turn、不决定何时结束用户说话。
- `AFE fetch` 返回错误时当前按可恢复问题处理：记录 warning，短暂 delay 后继续。

如果未来要把连续 AFE feed/fetch 失败升级为 fatal，需要先定义明确阈值、状态收口和测试用例；本次不引入该策略。

## 6. WakeNet 与 stream ring 策略

WakeNet：

- 只在 `active=true` 时生效。
- 200ms 内重复 wake 会被丢弃，避免重复触发 `wake_start`。
- 命中后状态变为 `SR_SERVICE_STATE_WAKE_DETECTED`，事件交给 AIService 消费。

Stream ring：

- 容量为 `SR_SERVICE_STREAM_RING_BYTES`。
- 只保存 AFE 后 mono PCM，不保存 ES7210 raw TDM。
- 写入端是 `sr_detect_task`，读取端是 `AIService` TX worker。
- 满时丢旧帧并限频打印日志，避免把延迟无限堆到 cloud。
- `wake_start` 成功后由 AIService 调用 `sr_service_stream_reset()`，再打开 input audio gate。

## 7. 与 AIService 的边界

```text
SRService
  -> emits WAKE_WORD
  -> provides AFE mono PCM stream

AIService
  -> owns AI Session
  -> consumes WAKE_WORD
  -> sends wake_start
  -> opens input audio gate
  -> sr_service_stream_read()
  -> ws_client_send_binary_stream_chunk()
  -> handles turn_new / output_text / binary PCM / turn_done / session_close / error
```

AIService 是会话 owner。SRService 不知道 session、turn、WebSocket、TTS 或 Footer。

播放中说“停下 / 别说了”等 stop intent 时，当前主路径依赖 cloud 流式 ASR 判断；协议层通过新的 `turn_new` 边界替代旧显式取消事件，SRService 不用本地 VAD 触发取消。

## 8. 验证点

- BOOT 长按后 SR active=true，同时 AIService 建立 session；未唤醒时 input gate 仍关闭。
- WakeNet 能产生 `SR_SERVICE_EVENT_WAKE_WORD`。
- WakeNet 后 `sr_service_stream_read()` 能持续读出 AFE 后 mono PCM。
- ringbuf 满时只丢旧帧并记录日志，不阻塞 feed/detect task。
- active=false 后 stream ring 被清空，后续重新 active 会 reset AFE buffer。
- Info 页 Mic RMS/peak 能反映输入变化。

## 9. 维护注意事项

- 不要把 VAD、turn capture、pre-roll 或 barge-in 逻辑零散加回 SRService；这些会显著扩大 SR public interface 和 AIService 状态机复杂度。
- 如果后续产品重新要求本地 VAD / barge-in，应作为新功能重新设计 SRService interface、AIService cancel 策略和端云协议协作，并补齐对应 L0/L1/L3 测试。
- SRService 的模块深度来自“隐藏 AudioService input + ESP-SR task + stream ring 细节”，对外只暴露 wake event 和 PCM stream。
