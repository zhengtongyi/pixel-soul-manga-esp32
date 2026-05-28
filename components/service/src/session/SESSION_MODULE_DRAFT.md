# Session 模块初步设计说明

## 1. 模块定位

`Session` 是设备侧 AI Session owner。它负责端云协议交互、会话上下文管理，以及把音频管道接起来。

新的核心边界：

```text
SRService -> audio_tx_ringbuf -> WebSocketTask -> cloud -> WebSocketTask -> audio_rx_ringbuf -> TTS/播放链路
```

这条音频链路应尽量自运行：

```text
- SRService 内部控制何时向 audio_tx_ringbuf 写 AFE PCM。
- WebSocketTask 在 connected 状态默认持续尝试从 audio_tx_ringbuf 读取并上传 binary。
- WebSocketTask 收到 cloud binary 后写入 audio_rx_ringbuf。
- TTS/播放链路从 audio_rx_ringbuf 消费并播放。
- Session 不逐帧干预 audio 数据，不决定每一段 PCM 是否上传或播放。
```

Session 只负责：

```text
- 创建并持有 WebSocketTask 需要的 queue / ringbuf 绑定
- 建立 WebSocket 后发送 session_start
- 接收 session_start_ack 后记录 session_id，进入 session active
- 收到 SR wake event 后发送 wake_start
- 维护 session_id / active_turn_id / active output context
- 处理 turn_new / output_text / turn_done / session_close / error
- 通过 SRService active/stop 和管道 clear/reset 控制音频链路生命周期
- 在打断、关闭或错误收口时执行 clear/reset
```

Session 不负责：

```text
- 不解析 JSON 字段细节，交给 Protocol
- 不直接读写 socket，交给 WebSocketTask
- 不直接读麦克风，交给 SRService
- 不直接驱动 I2S/codec，交给 AudioService / TTS/播放链路
- 不做 ASR、Agent、TTS provider 调用
- 不逐帧搬运、筛选或修改音频数据
- 不控制 WebSocketTask 的上行音频 gate；WebSocketTask 已取消该接口
- 不做本地 VAD、endpointing 或 stop intent
- 不操作页面对象、按键回调或底层驱动
```

一句话边界：

```text
Protocol 管消息格式；WebSocketTask 管 WebSocket IO 和 ringbuf 搬运；SRService 管 wake 和上行 PCM source；TTS/播放链路管下行 PCM sink；Session 管协议会话和管道生命周期。
```

## 2. 当前代码确认

### 2.1 WebSocketTask ringbuf 读取现状

精简后 [websocket_task.c](../websocket/websocket_task.c) 的上行读取逻辑是：

```text
websocket_audio_tx_ringbuf_get()
  -> if state != WS_STATE_CONNECTED: return
  -> rb_read(audio_tx_ringbuf, ..., 0)
  -> 有数据则 websocket_send_binary()
  -> 没数据则本轮返回
```

也就是说：

```text
- WebSocketTask 不再暴露 websocket_task_set_audio_tx_enabled()。
- WebSocketTask connected 后默认持续尝试读取 audio_tx_ringbuf。
- audio_tx_ringbuf 为空不是错误，不会发送 binary frame。
- WebSocket disconnected / closed 后自然不读 ringbuf。
```

这符合“外部只提供数据，不控制 WebSocketTask 上行音频 gate”的方向。是否有音频上传，主要由 SRService 是否向 `audio_tx_ringbuf` 写入数据决定。

### 2.2 SRService ringbuf 写入现状

SRService 已经符合“内部控制写入”的方向：

```text
- active=true 后 WakeNet 生效。
- wakeup 命中后由 SRService 内部打开 stream gate。
- SRService 自己向 shared audio_tx_ringbuf 写 AFE 后 mono PCM。
- active=false / stop / clear 时 SRService 关闭 stream gate 并 reset shared ringbuf。
```

因此 Session 不需要从 SRService 拉音频，也不需要告诉 WebSocketTask “这一帧要不要上传”。Session 只需要在配置时把同一个 `audio_tx_ringbuf` 接给 SRService 和 WebSocketTask。

## 3. 当前可复用模块

### 3.1 Protocol

文件：

```text
components/service/include/protocol.h
components/service/src/protocol/protocol.c
```

Session 使用：

```text
protocol_build_session_start()
protocol_build_wake_start()
protocol_build_session_close()
protocol_build_error()
protocol_parse_text()
```

Session 不手写协议 JSON。

### 3.2 WebSocketTask

文件：

```text
components/service/include/websocket_task.h
components/service/src/websocket/websocket_task.c
```

Session 使用：

```text
websocket_task_create()
websocket_task_start()
websocket_task_notify_connect()
websocket_task_send_json()
websocket_task_close()
websocket_task_get_state()
```

Session 为 WebSocketTask 提供：

```text
tx_queue
rx_queue
audio_tx_ringbuf
audio_rx_ringbuf
```

### 3.3 SRService

文件：

```text
components/service/include/sr_service.h
components/service/src/sr/
```

Session 关注：

```text
sr_service_start(config, cb, ctx)
sr_service_set_active(true/false)
SR_SERVICE_EVENT_WAKE_WORD
SR_SERVICE_EVENT_ERROR
```

Session 只消费 wake event 来发送 `wake_start`；音频是否写入 ringbuf 由 SRService 内部决定。

### 3.4 TTS/播放链路

下行 cloud binary audio 由 WebSocketTask 写入 `audio_rx_ringbuf`。

播放链路建议独立消费 `audio_rx_ringbuf`：

```text
WebSocketTask -> audio_rx_ringbuf -> TTS/播放 worker -> AudioService output
```

Session 只根据 `turn_new / turn_done / session_close` 维护输出上下文，并在打断或关闭时通知播放链路 clear/reset；不逐帧播放。

## 4. 建议文件边界

初版建议：

```text
components/service/include/session.h
components/service/src/session/session.c
components/service/src/session/SESSION_MODULE.md
components/service/src/session/test/
```

说明：

```text
session.h
  - lifecycle API、配置、snapshot、少量管道控制 API

session.c
  - session owner task、WebSocket rx loop、SR event bridge、协议消息处理、管道 reset

SESSION_MODULE.md
  - 本文件后续随实现更新为实际模块说明

test/
  - session TDD 测试计划、mock WebSocket/SR/播放链路场景
```

初版不要拆太多文件。只有当 `session.c` 同时承担明显不相关职责时，再拆 `session_audio_pipeline.c` 或 `session_websocket.c`。

## 5. 对外 API 草案

### 5.1 配置

```c
typedef struct {
    const char *client_id;
    const char *websocket_uri;
    ringbuf_handle_t audio_tx_ringbuf;
    ringbuf_handle_t audio_rx_ringbuf;
    uint32_t server_message_timeout_ms;
    uint32_t json_queue_len;
} session_config_t;
```

字段含义：

```text
client_id
  - 写入 session_start

websocket_uri
  - 传给 WebSocketTask

audio_tx_ringbuf
  - 上行音频管道：SRService 写，WebSocketTask 读

audio_rx_ringbuf
  - 下行音频管道：WebSocketTask 写，TTS/播放链路读

server_message_timeout_ms
  - 默认 60s，对应协议 server_message_timeout

json_queue_len
  - 创建 WebSocketTask tx/rx queue
```

### 5.2 生命周期

```c
esp_err_t session_start(const session_config_t *config);
esp_err_t session_stop(void);
session_snapshot_t session_get_snapshot(void);
```

语义：

```text
session_start()
  - 绑定 audio_tx_ringbuf / audio_rx_ringbuf
  - 创建 queue / WebSocketTask
  - 启动 Session task
  - 启动 WebSocketTask 并 notify connect
  - session_start_ack 后按策略启动或恢复 SRService active

session_stop()
  - 如有 active session，发送 session_close(reason=client_request)
  - sr_service_set_active(false)
  - clear/reset 上下行 ringbuf 或通知对应 owner reset
  - 关闭 WebSocketTask
  - 清理 session 上下文

session_get_snapshot()
  - 返回诊断信息，不暴露内部队列或 task handle
```

### 5.3 管道控制

Session 不再控制 WebSocketTask audio tx gate；只控制数据源和管道 reset：

```c
esp_err_t session_set_pipeline_active(bool active);
esp_err_t session_clear_audio_pipeline(void);
```

语义：

```text
session_set_pipeline_active(true)
  - 允许 SR -> WebSocket -> TTS 管道自运行
  - 对 SRService 表现为 sr_service_set_active(true)
  - 对播放链路表现为允许消费 audio_rx_ringbuf
  - WebSocketTask 无需额外 audio tx enable，connected 后默认读 audio_tx_ringbuf

session_set_pipeline_active(false)
  - 暂停整条音频数据源/消费链路
  - SRService 不继续写上行 ringbuf
  - 播放链路暂停或停止消费
  - WebSocketTask 仍保持连接层语义；ringbuf 空时不会发送 binary

session_clear_audio_pipeline()
  - 用于打断、turn replacement、session close 或错误收口
  - 清上行旧 PCM，避免旧音频继续上传
  - 清下行旧 PCM，避免旧回复继续播放
```

如果初版还没有播放模块，`session_clear_audio_pipeline()` 可以先只覆盖 SR/WebSocket ringbuf，文档中保留播放链路 reset 位置。

## 6. 内部状态草案

Session 只维护会话和管道状态，不维护音频帧状态。

```c
typedef enum {
    SESSION_STATE_IDLE = 0,
    SESSION_STATE_CONNECTING,
    SESSION_STATE_WAIT_START_ACK,
    SESSION_STATE_ACTIVE,
    SESSION_STATE_CLOSING,
    SESSION_STATE_ERROR,
} session_state_t;
```

上下文字段：

```text
session_id[64]
active_turn_id[64]
active_output_context bool
pipeline_active bool
last_server_message_ms
last_error
```

不再保留 `audio_tx_enabled` 作为业务状态；WebSocketTask 也不再暴露该状态。

## 7. 关键业务流

### 7.1 建连与 session_start

```text
session_start(config)
  -> bind audio_tx_ringbuf / audio_rx_ringbuf
  -> create queues / WebSocketTask
  -> websocket_task_start()
  -> websocket_task_notify_connect()
  -> wait WS_STATE_CONNECTED
  -> protocol_build_session_start(client_id)
  -> websocket_task_send_json()
  -> state = WAIT_START_ACK
```

收到：

```text
WEBSOCKET_RX_JSON(session_start_ack)
  -> protocol_parse_text()
  -> 校验 accepted=true
  -> 保存 session_id
  -> session_set_pipeline_active(true)
  -> state = ACTIVE
```

### 7.2 本地唤醒与 wake_start

SRService 回调只投递轻量 wake 事件给 Session task：

```text
SR_SERVICE_EVENT_WAKE_WORD
  -> Session task
  -> if state == ACTIVE:
       protocol_build_wake_start(session_id)
       websocket_task_send_json()
```

注意：

```text
- wake_start 是协议通知，不再作为打开 WebSocket audio tx gate 的触发点。
- SRService wake 后会自行向 audio_tx_ringbuf 写入 AFE PCM。
- WebSocketTask connected 时默认持续读取 audio_tx_ringbuf。
- audio_tx_ringbuf 没数据时 WebSocketTask 空读返回，不产生 binary frame。
```

### 7.3 Server turn 消息处理

```text
turn_new
  -> 校验 session_id 匹配当前 session
  -> active_turn_id = msg.turn_id
  -> active_output_context = true
  -> session_clear_audio_pipeline() 的下行部分可用于打断旧播放
  -> 旧 turn 未 done 时被隐式取代

output_text
  -> 校验 session_id + turn_id 匹配
  -> 输出事件或保存最近文本
  -> 不影响音频管道是否继续自运行

turn_done
  -> 校验 session_id + turn_id 匹配
  -> active_output_context = false
  -> 可通知播放链路当前输出上下文结束
```

迟到消息处理：

```text
- session_id 不匹配：丢弃；如需要观测，可发送 error(session_id_mismatch)
- turn_id 不匹配：丢弃
- 新 turn_new 到达：强制替换旧 active_turn_id，并 clear/reset 旧下行输出
```

### 7.4 session_close

Client 主动关闭：

```text
session_stop()
  -> if state == ACTIVE:
       protocol_build_session_close(reason=client_request)
       websocket_task_send_json()
  -> session_set_pipeline_active(false)
  -> session_clear_audio_pipeline()
  -> websocket_task_close()
  -> state = IDLE
```

Server 下发关闭：

```text
session_close
  -> 校验 session_id
  -> session_set_pipeline_active(false)
  -> session_clear_audio_pipeline()
  -> websocket_task_close()
  -> state = CLOSING / IDLE
```

session_id 缺失或不匹配：

```text
- 不清理当前 active session
- 不关闭当前音频管道
- 发送 error(code=session_id_mismatch, scope=session)
```

### 7.5 打断与 reset

打断不是逐帧控制，而是管道级 reset：

```text
new turn_new replaces old turn
  -> active_turn_id = new_turn_id
  -> clear/reset 下行旧 audio_rx_ringbuf 或通知播放链路停止旧输出

用户或系统请求中断
  -> session_clear_audio_pipeline()
  -> 根据语义决定是否保持 session active
```

上行旧 PCM 的 clear 由 SRService wake/open/close 策略承担；Session 只在关闭、错误或明确打断时调用管道 reset。

## 8. 超时策略

协议定义 Client 侧 `server_message_timeout` 是“无 Server text 或 binary frame”。

当前 WebSocketTask 现状：

```text
- text frame 投递 WEBSOCKET_RX_JSON，Session 可感知。
- binary frame 直接写 audio_rx_ringbuf，Session 当前不可感知。
```

在“音频链路自运行”的设计下，不建议为了 Session 首版强行逐帧观测 binary。可选策略：

```text
方案 A：首版按 Server JSON 消息刷新 last_server_message_ms。
方案 B：WebSocketTask 增加只读 activity 计数或 timestamp，但仍不把 binary 业务交给 Session。
```

建议：首版采用方案 A，后续如果确实需要严格协议超时，再给 WebSocketTask 增加 `last_rx_frame_ms` 这类诊断字段，而不是让 Session 接管 binary frame。

## 9. 任务模型建议

Session 自己有一个 task，处理协议和少量管道控制；音频链路不进入 Session 主循环。

输入来源：

```text
- WebSocketTask rx_queue: WEBSOCKET_RX_JSON / CLOSED / ERROR
- SRService callback: WAKE_WORD / ERROR，转成 Session 内部事件
- public API: start / stop / set_pipeline_active / clear_audio_pipeline
- timer: server_message_timeout
```

主循环保持线性：

```text
poll websocket rx_queue
poll session internal queue
check timeout
handle one control/protocol event
```

不在 Session task 内：

```text
- rb_read(audio_tx_ringbuf)
- rb_write(audio_rx_ringbuf)
- audio_service_write_output()
- VAD / endpointing / stop intent
```

## 10. 错误处理原则

Session 只处理真实边界错误：

```text
- WebSocket connect/send/recv/close error
- protocol_parse_text() 失败
- session_start_ack rejected 或 media config 不匹配
- session_id mismatch
- SRService fatal error
- server_message_timeout
```

收口策略：

```text
server_busy
  -> 保持 session active
  -> 不关闭音频管道

protocol_error / invalid_media_config / unsupported_message_type
  -> 发送 error 或 session_close(reason=protocol_error)
  -> session_set_pipeline_active(false)
  -> session_clear_audio_pipeline()
  -> websocket_task_close()

session_id_mismatch
  -> 发送 error(code=session_id_mismatch)
  -> 不关闭当前 active session
  -> 不关闭当前音频管道
```

## 11. TDD 实现建议

按垂直切片推进：

```text
1. session_start() 创建 WebSocketTask，绑定上下行 ringbuf，发送 session_start
2. session_start_ack 后 state=ACTIVE 且保存 session_id
3. session_start_ack 后启动 pipeline，使 SRService 可写 audio_tx_ringbuf
4. SR wake event 只触发 wake_start，不再控制 WebSocketTask audio tx gate
5. turn_new 替换 active_turn_id，并触发旧下行输出 reset
6. output_text / turn_done 只接受当前 turn
7. session_close 匹配 session_id 时关闭管道并 reset
8. session_id_mismatch 不关闭 session，也不关闭管道
9. server_busy 保持 ACTIVE 和 pipeline_active
10. server_message_timeout 发送 session_close 并关闭管道
```

测试建议放在：

```text
components/service/src/session/test/
```

测试优先验证控制行为，不验证音频帧内容：

```text
- SR 写 ringbuf、WebSocket 读 ringbuf、播放链路读 ringbuf 是各自模块测试范围。
- Session 测试只验证 ringbuf 是否被正确接入、SRService active 是否正确调用、reset 是否触发。
```

## 12. 初版不做事项

```text
- 不实现真实 provider ASR/Agent/TTS
- 不实现本地 VAD 或 stop intent
- 不在 SRService 回调里直接发 WebSocket 消息
- 不把 Protocol 字段解析复制到 Session
- 不把 WebSocketTask 改成协议感知模块
- 不做自动重连策略
- 不做复杂 UI 状态机
- 不在 Session 中逐帧读取、写入或播放音频
```

## 13. 实现前仍需确认的问题

1. `session_clear_audio_pipeline()` 初版是否需要直接 reset ringbuf，还是只调用 SRService/播放链路各自的 clear API？
2. TTS/播放链路的 owner 是否已经确定为 `tts_player`，Session 是否只发 reset/active 通知？
3. `server_message_timeout` 首版是否按 JSON 消息近似实现？

初步建议：WebSocketTask 已取消 `websocket_task_set_audio_tx_enabled()`；Session 后续只控制 SRService active、播放链路 active 和管道 clear/reset。
