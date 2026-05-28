# SRService 模块说明

## 1. 一句话定位

`SRService` 是设备侧 WakeNet + AFE mono PCM source。它负责打开麦克风输入、驱动 ESP-SR AFE、检测唤醒词，并在唤醒后把 AFE 后的单通道 PCM 写入调用方提供的 `sr_ringbuf`。

当前主链路：

```text
AudioService input
  -> sr_feed_task
  -> ESP-SR AFE
  -> sr_detect_task
  -> WakeNet event
  -> after wake: shared audio_tx_ringbuf
  -> upper session/network consumer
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
components/service/src/sr/test/
```

| 文件 | 职责 |
| --- | --- |
| `sr_service.h` | 对外 API、状态、事件、配置和 snapshot |
| `sr_service.c` | public API、ESP-SR backend、feed/detect task、WakeNet 状态机 |
| `sr_service_helpers.c` | 私有辅助：锁、时间、共享 ringbuf 写入、音量/trace 统计、AudioService input 封装 |
| `sr_service_internal.h` | `src/sr` 内部共享结构和 helper 原型，不属于 public API |
| `test/` | SR 模块测试计划和 PC 侧测试脚本 |

公共边界只有 `components/service/include/sr_service.h`。App 不应包含或消费 SRService。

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

SRService 不再产生 `SPEECH_START / SPEECH_END / TIMEOUT / INTERRUPT`。业务分段、endpointing 和 stop intent 由更上层链路处理；设备侧只提供 WakeNet 和 AFE mono PCM source。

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
  -> sr_process_afe_result_locked(res)
  -> 可选打印 AFE trace
  -> 如有新 wake 则 emit WAKE_WORD
```

关键规则：

- `res->wakeup_state == WAKENET_DETECTED` 时由 `sr_wakeup_open_locked()` 统一完成 wake 去重、状态更新、stream gate 打开和 shared ringbuf reset。
- `res->data` 是 AFE 后输出，格式为 `pcm_s16le / 16000Hz / mono / 16-bit`。
- 唤醒前只检测，不写 ringbuf。
- 唤醒后写入调用方传入的 `audio_tx_ringbuf`，由上层会话/网络模块决定何时读取和上传。
- `RMS/peak` 只用于 Info 页 Mic 诊断，不参与本地 VAD 判定。
- detect task 不做协议、不创建 turn、不决定何时结束用户说话。
- `AFE fetch` 返回错误时当前按可恢复问题处理：记录 warning，短暂 delay 后继续。

如果未来要把连续 AFE feed/fetch 失败升级为 fatal，需要先定义明确阈值、状态收口和测试用例；本次不引入该策略。

## 6. WakeNet 与 shared ringbuf 策略

WakeNet：

- 只在 `active=true` 时生效。
- 200ms 内重复 wake 会被丢弃，避免重复触发 wake 事件。
- 命中后由 `sr_wakeup_open_locked()` 统一更新 `last_wake_ms / state / stream_enabled` 并 reset shared ringbuf。
- `active=false`、stop 和 runtime clear 统一通过 `sr_wakeup_close_locked()` 关闭 stream gate 并 reset shared ringbuf。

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
  -> writes AFE mono PCM into shared audio_tx_ringbuf after wake

Upper session/network flow
  -> consumes WAKE_WORD
  -> sends wake_start / controls WebSocket audio tx gate
  -> owns session, turn, WebSocket, TTS and Footer policy
```

SRService 不知道 session、turn、WebSocket、TTS 或 Footer。

播放中说“停下 / 别说了”等 stop intent 时，当前主路径依赖云端流式 ASR 判断；SRService 不用本地 VAD 触发取消。

## 8. 验证点

- active=true 后 WakeNet 能产生 `SR_SERVICE_EVENT_WAKE_WORD`。
- WakeNet 前 shared `audio_tx_ringbuf` 不应写入 AFE PCM。
- WakeNet 后 shared `audio_tx_ringbuf` 能持续读出 AFE 后 mono PCM。
- ringbuf 满时只丢当前帧并记录日志，不阻塞 feed/detect task。
- active=false 后 stream gate 关闭，shared ringbuf 被清空，后续重新 active 会 reset AFE buffer。
- Info 页 Mic RMS/peak 能反映输入变化。

## 9. 维护注意事项

- 不要把 VAD、turn capture、pre-roll 或 barge-in 逻辑零散加回 SRService；这些会显著扩大 SR public interface 和上层状态机复杂度。
- 如果后续产品重新要求本地 VAD / barge-in，应作为新功能重新设计 SRService interface、cancel 策略和端云协议协作，并补齐对应 L0/L1/L3 测试。
- SRService 的模块深度来自“隐藏 AudioService input + ESP-SR task 细节”，对外只暴露 wake event、运行门控和 shared ringbuf 写入能力。
