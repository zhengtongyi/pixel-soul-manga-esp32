# 设备协议

本文说明设备侧当前实现的 `ai-session-ws/1` WebSocket 协议边界。协议只描述设备可见消息和数据流；云端 ASR、Agent、TTS、endpointing 和 provider runtime 不在本仓库实现。

## 传输

```text
WebSocket text frame   JSON message
WebSocket binary frame PCM audio
```

固定音频格式：

```text
format          pcm_s16le
sample_rate     16000
channels        1
bits_per_sample 16
```

设备在 `session_start` 中声明 input/output media config；`session_start_ack` 必须确认同一组固定 media config，否则设备按协议错误收口。

## 主流程

```text
Client(Device)                              Server(Cloud)
  |--- WebSocket connect -------------------->|
  |--- session_start ------------------------>|
  |<-- session_start_ack ---------------------|
  |--- wake_start --------------------------->|
  |--- binary input PCM --------------------->|
  |--- binary input PCM --------------------->|
  |<-- turn_new ------------------------------|
  |<-- output_text ---------------------------|
  |<-- binary output PCM ---------------------|
  |<-- turn_done -----------------------------|
  |--- binary input PCM --------------------->|
  |<-- turn_new ------------------------------|
  |<-- output_text / binary PCM / turn_done --|
  |--- session_close ------------------------>|
```

## Client -> Server

| 消息 | 说明 |
|---|---|
| `session_start` | WebSocket connect 后第一帧；声明协议版本、client_id 和固定媒体配置。 |
| `wake_start` | AI Session active 后，本地 WakeNet 命中时发送；它不创建 turn，只是 binary PCM 上传前置条件。 |
| binary input PCM | `wake_start` 后上传；由 `SRService` 在 Voice Activity 和发布授权打开时写入上行 ringbuf。 |
| `turn_terminate` | 设备主动终止当前 turn，例如 KEY 播放期打断；session 保持 active。 |
| `session_close` | 设备主动结束当前 session，例如用户退出、server message timeout 或本地错误。 |
| `error` | 设备上报可观测协议错误，例如 `session_id_mismatch`。 |

## Server -> Client

| 消息 | 说明 |
|---|---|
| `session_start_ack` | 确认 session active，返回 `session_id` 和固定媒体配置。 |
| `turn_new` | 新 turn 强边界，携带 `turn_id` 和可选 ASR 文本。 |
| `output_text` | 可显示文本，更新 Footer；不作为 binary audio metadata。 |
| binary output PCM | 当前 active output context 的音频；无 JSON metadata。 |
| `turn_done` | 当前 turn 正常完成；设备等待本地播放 drain 后回 `LISTENING`。 |
| `turn_terminate_ack` | 云端确认 turn terminate 请求；ACK 不驱动本地停播。 |
| `session_close` | 云端结束 session；设备校验 session_id 后收口。 |
| `error` | 云端协议或业务错误。 |

## ID 与上下文

| 字段 | 所属方 | 说明 |
|---|---|---|
| `client_id` | Device | 默认由设备身份派生。 |
| `session_id` | Server | `session_start_ack` 分配；设备后续 JSON 携带。 |
| `turn_id` | Server | `turn_new` 分配；设备只保存当前 active output context。 |
| `trace_id` | 双方 | 可选日志关联字段。 |

设备不生成业务 `turn_id`。设备使用当前 WebSocket、`session_id`、`turn_id` 和本地 generation 保护 UI 与播放状态，迟到旧消息必须丢弃。

## 上行音频发布规则

`WebSocketTask` 不提供业务 audio gate。它只要 connected，就会尝试从 `audio_tx_ringbuf` 读取并发送 binary frame。

上行是否产生 PCM 由上层控制：

```text
AppAIRuntime
  -> Session snapshot
  -> Session voice_input_open
  -> Session audio_publish_enabled
  -> SRService 写 audio_tx_ringbuf
```

关键时机：

- `wake_start` 到 wake greeting 播放完成前，`voice_input_open=false`，不允许发布用户输入。
- 正式 `LISTENING` 输入窗口内，Voice Activity START 后先清空上行 ringbuf 并打开 audio publish，再发布 voice prefix。
- `THINKING / SPEAKING / ERROR / user_exit` 时关闭 audio publish。

## 下行输出规则

- `turn_new` 是新的输出上下文边界。
- `output_text` 只更新 Footer，不启动播放。
- binary output PCM 只有在当前 active output context 存在且下行 gate 打开时才进入播放 ringbuf。
- 新 `turn_new` 替换旧 turn；旧 turn 的迟到文本、音频和 `turn_done` 都应丢弃。
- `turn_done` 不关闭 session；设备等本地播放 drain 后回 `LISTENING`。

## turn_terminate 播放期打断

当前设备侧 KEY 单击播放期打断是协议级 turn 终止。设备先本地立即停播，再发送 `turn_terminate` 通知云端取消当前 turn；本地 UX 不等待 ACK。

```text
session_terminate_turn("key_click")
  -> 清空本地下行 PCM
  -> 关闭 audio publish 并清空已排队的上行 PCM
  -> 关闭旧 turn 下行 gate
  -> active_turn_id = "-1"
  -> 回 LISTENING
  -> 发送 turn_terminate
```

```json
{
  "type": "turn_terminate",
  "session_id": "sess_001",
  "turn_id": "turn_002",
  "trace_id": "key_click_interrupt_001",
  "reason": "key_click"
}
```

云端返回：

```json
{
  "type": "turn_terminate_ack",
  "session_id": "sess_001",
  "turn_id": "turn_002",
  "trace_id": "key_click_interrupt_001",
  "accepted": true,
  "reason": "key_click"
}
```

`turn_terminate_ack.accepted=true` 表示云端已接收请求并使当前 turn 失效；不表示 Agent/TTS provider 已完全退出。`accepted=false` 不恢复设备旧输出，设备仍保持 `LISTENING`。KEY 后设备把 `active_turn_id` 置为无效值，旧 turn 的 `output_text / turn_done / turn_terminate_ack` 都通过 turn_id 不匹配直接忽略；只有新的 `turn_new` 会恢复下行 gate。

## 超时和关闭

| 场景 | 行为 |
|---|---|
| `server_message_timeout_ms` | 设备发送 `session_close(reason="server_message_timeout")` 并收口。 |
| 用户退出 | 设备发送 `session_close(reason="user_exit")`。 |
| 云端 `input_audio_idle_timeout` | 设备按正常 server close 收口。 |
| 云端 `server_busy` 且 retryable | Session 保持 active，Footer 显示可恢复 busy/error。 |
| `session_id` 缺失或不匹配 | 设备发送 `error(code="session_id_mismatch")`，不关闭当前 session。 |

## 安全边界

- 设备不保存第三方 API key。
- 云端内部 agent session key 不下发设备。
- 设备日志、UI 和 AppEvent 不输出云端内部密钥或 provider key。
- 真实 provider 配置、模型权重、record 和运行日志不进入设备仓库。
