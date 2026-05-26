# AIService 模块说明

## 1. 模块定位

`AIService` 是设备侧 AI Session owner，也是 `SRService` 事件的唯一业务消费者。App 只负责打开或关闭 AI 模式，并消费 `AI_SERVICE_EVENT_*` 更新 AI Footer；App 不直接读取麦克风、不直接操作 WebSocket。

当前主路径：

```text
BOOT long press
  -> ai_service_set_enabled(true)
  -> AIService enables SRService
  -> WebSocket connect
  -> session_start
  -> session_start_ack(session_id)
  -> session active, input_audio_gate_open=false

SR WAKE_WORD
  -> wake_start(reason="wake_word")
  -> sr_service_stream_reset()
  -> input_audio_gate_open=true
  -> TX worker 持续发送 AFE 后 mono PCM binary frame

Cloud endpointing
  -> turn_new(turn_id)
  -> output_text
  -> 独立连续 binary PCM
  -> turn_done
  -> session 保持 active，gate 保持 open，等待后续输入

BOOT long press while active
  -> session_close(reason="client_request")
  -> close input gate, stop playback, close WsClient
  -> IDLE, session_open=false
```

AIService 负责：

- 启停 `SRService` active 门控。
- 管理 `session_starting / session_open / input_audio_gate_open / pending_wake`。
- 保存 Server 下发的 `session_id / active_turn_id`，设备侧不生成业务 `turn_id / stream_id`。
- 通过 `WsClient` 发送 `session_start / wake_start / binary PCM / session_close`。
- 处理 `session_start_ack / turn_new / output_text / binary audio / turn_done / session_close / error`。
- 调用 `AudioService` 播放 cloud 返回的独立 binary PCM。
- 用 session 级 `server_message_timeout_ms` 收口长时间无 Server 消息的会话。

AIService 不负责：

- 不实现 AFE、WakeNet、VAD 或麦克风采集细节。
- 不做本地 VAD turn capture，不生成本地 speech start/end。
- 不直接操作 UI。
- 不维护 Wi-Fi 配网状态。
- 不保存 provider key 或 cloud 内部 `agent_session_key`。

## 2. 文件边界

```text
components/service/include/ai_service.h
components/service/src/ai/ai_service.c
components/service/src/ai/ai_service_worker.h
components/service/src/ai/ai_service_worker.c
```

| 文件 | 职责 |
| --- | --- |
| `ai_service.h` | 对外 API、状态、事件、配置和 snapshot |
| `ai_service.c` | public API、配置解析、命令队列、SR callback、snapshot/event、session 辅助函数 |
| `ai_service_worker.h` | worker 内部共享上下文、命令类型和私有辅助接口 |
| `ai_service_worker.c` | TX/RX worker 主线、session 建立、音频 gate、cloud 下行处理、播放、关闭和超时 |

## 3. Public API

```c
esp_err_t ai_service_init(const ai_service_config_t *config);
esp_err_t ai_service_start(void);
esp_err_t ai_service_set_enabled(bool enabled);
esp_err_t ai_service_start_session(void);
esp_err_t ai_service_stop_session(void);
esp_err_t ai_service_cancel(void);
esp_err_t ai_service_end(void);
```

主链路只由 App 调用：

- 进入 AI 模式：`ai_service_set_enabled(true)`，立即创建 AI Session。
- 退出 AI 模式：`ai_service_set_enabled(false)`，发送 `session_close(reason="client_request")` 并收口。
- 唤醒词：AIService 内部消费 `SR_SERVICE_EVENT_WAKE_WORD`，发送 `wake_start` 后打开 input audio gate。

`ai_service_start_session()` 保留为测试/调试入口。设备侧不提供离散 PCM turn public API；当前协议主路径只允许 WakeNet 后通过 input audio gate 持续上传 AFE mono PCM。

## 4. Worker 模型

```text
TX worker:
  enabled=false -> disabled 收口并等待 notify
  no session/client -> 等待 START_SESSION 或 SR/APP command
  session active + gate closed -> 等待 WAKE_WORD 或 APP command
  session active + gate open -> 轮询 command queue + sr ringbuf
  ringbuf 有数据 -> ws_client_send_binary_stream_chunk()
  ringbuf 无数据 -> 10ms sleep

RX worker:
  rx_enabled=false -> 等待 notify
  rx_enabled=true -> ws_client_recv_next_timeout(..., 5000ms)
  5s recv timeout -> warning，session 保持 active
  real server frame -> feed session message progress
  60s 无 Server text/binary frame -> session_close(reason="server_message_timeout")
```

设计取舍：

- session active 与 input audio gate 分离；BOOT 进入 AI 后 session 可以 active，但 WakeNet 前不上传 PCM。
- TX/RX 分离后，持续上传音频不会阻塞 cloud 下行事件接收。
- `WsClient` 允许一个发送侧和一个接收侧并行；发送侧用 `send_lock` 保证帧顺序。
- `ai_service_cleanup_runtime()` 先停 RX，再等 RX 退出 recv，最后销毁 `WsClient`，避免跨 task 释放底层 transport。
- `output_text` 只更新 Footer 文本；独立 binary PCM 首帧才启动 AudioService output，后续帧连续 write，直到当前输出上下文结束或 session 收口。
- 未识别 JSON `type` 统一按协议错误处理，不保留旧消息专用兼容分支。

## 5. SR 事件消费规则

```text
WAKE_WORD:
  session_starting -> pending_wake=true
  session_active && gate closed -> send wake_start, reset SR stream, open gate
  session_active && gate open -> drop duplicate wake
  wake_start send failed -> close gate, session error strategy, do not upload PCM

ERROR:
  AI_SERVICE_EVENT_ERROR
```

SRService 只提供 WakeNet 事件和 AFE mono PCM stream。业务分段、endpointing、stop intent 和 turn 分配由 cloud 侧处理。Server 下发 `turn_new` 是新的输出上下文边界；如果旧 turn 尚未结束，设备停止旧播放并丢弃旧 turn 的迟到文本。

## 6. Cloud 事件语义

| Server message | AIService 行为 |
| --- | --- |
| `session_start_ack` | 标记 session active，保存 Server 下发的 `session_id`。 |
| `turn_new` | 保存 `active_turn_id`，停止旧播放，进入 `THINKING`。 |
| `output_text` | 仅当前 `session_id / turn_id` 匹配时更新 Footer。 |
| binary audio | 归属当前 active output context；无 active turn 时丢弃。 |
| `turn_done` | 停止当前输出，清理 turn，session/gate 保持 active。 |
| `session_close(input_audio_idle_timeout/no_voice_timeout)` | 正常远端收口，进入 DONE/IDLE，不记协议错误。 |
| `error(server_busy, retryable=true, scope=session)` | 显示 busy/可恢复状态，保持 WebSocket、session 和 input gate。 |
| 明确归属其他 session 的 error | 返回 `session_id_mismatch`，保持当前 WebSocket、session、gate 和 playback。 |
| 其他 fatal error / protocol error | 关闭 gate，停止播放，按 session 错误策略收口。 |

## 7. Timeout 策略

设备侧有两层超时：

```text
WsClient single recv timeout = 5000ms
AIService server_message_timeout_ms = 60000ms
```

规则：

- `WS_CLIENT_RESULT_TIMEOUT` 只表示一次 receive 没拿到 frame，打 warning 后继续。
- 只有收到真实 Server text/binary frame 才刷新 session message progress。
- 触发 `server_message_timeout_ms` 后 best-effort 发送 `session_close(reason="server_message_timeout")`，关闭 gate、停止播放、回到 IDLE。
- Server 主动 `session_close(reason="input_audio_idle_timeout")` 或 `session_close(reason="no_voice_timeout")` 是正常收口，不记录为协议错误或 SR 错误。

## 8. 验证点

- BOOT 长按后立即出现 `session_start -> session_start_ack`，WakeNet 前不上传 PCM。
- WakeNet 后出现 `wake_start(reason="wake_word")`，成功后才打开 input gate 并上传 binary PCM。
- `wake_start` 发送失败后不继续盲目上传 PCM。
- `turn_new` 替代旧输出上下文，旧 turn 迟到文本或音频不会覆盖当前 UI/播放。
- `turn_done` 不关闭 session，不关闭 input gate。
- `server_busy` 保持 session/gate/WebSocket。
- wrong-session `server_busy` 只上报 `session_id_mismatch`，不破坏当前 active session。
- `input_audio_idle_timeout / no_voice_timeout` 按正常 DONE 退出 AI 模式。
- `server_message_timeout_ms` 到期后设备主动发送 `session_close(reason="server_message_timeout")`。
