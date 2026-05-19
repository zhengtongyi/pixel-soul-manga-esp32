# cloud_new/app 业务需求

## 1. 定位

`cloud_new/app` 是设备 WebSocket 入口层，负责真实连接接入、设备协议收发、单设备 session 生命周期和 `VoicePipeline` 编排调用。

主链路：

```text
ESP32 Device
  -> WebSocket server
  -> Gateway
  -> DeviceSession
  -> VoicePipeline
  -> ASR / Agent / TTS
```

app 层负责：

- 接收真实 WebSocket 连接。
- 第一帧读取并校验 `connect`。
- 为每个设备连接创建 `DeviceSession`。
- 由 `DeviceSession` 拥有后续 WebSocket 收发。
- 下发 `connect_ack / hello_ack / event / audio_chunk / error / disconnect`。
- 保证下行不暴露 `agent_session_key`。

app 层不负责：

- provider 进程启动/停止。
- provider 具体 API 细节。
- 长期设备记忆、用户系统或后台管理。
- 设备侧 UI 状态机。

## 2. server

`server.py` 只做真实 WebSocket server 和 frame 适配：

- JSON 必须是 text frame。
- audio 必须是 binary frame。
- 非法 JSON / 非 object JSON / frame 类型错误，返回最小 error 并关闭连接。
- server 不理解 `hello / audio / cancel / end` 业务语义。

默认 idle timeout：

```text
CLOUD_NEW_IDLE_TIMEOUT_S 默认 60 秒
```

如果环境变量为空，使用 60 秒；如果设置为 `0/none/off/false`，关闭 idle timeout。

## 3. Gateway

Gateway 是设备连接入口：

1. 读取第一帧 `connect`。
2. 校验 `device_id` 和 input/output audio config。
3. 创建 `DeviceSession`。
4. 将连接交给 `DeviceSession.run(connect_payload)`。
5. `run()` 返回后清理当前 `device_id` 映射。

Gateway 不消费普通业务消息，不调用 ASR/Agent/TTS。

## 4. DeviceSession

`DeviceSession` 是单设备连接 owner。

它持有：

- `device_id`
- `active_session_id`
- `agent_session_key`
- `current_turn_id`
- `DeviceAudioConfig`
- 一个常驻 `voice_worker`

`DeviceSession` 处理：

- `hello`
- `audio metadata + binary`
- `cancel`
- `end`
- idle timeout cleanup
- transport close cleanup

## 5. hello

`hello` 表示设备进入 AI 会话：

```json
{
  "type": "hello",
  "session_id": "sess_xxx",
  "cold_start_warmup": true
}
```

规则：

- `session_id` 必须由设备提供。
- 首次合法 `hello` 创建 active session。
- `cold_start_warmup=true` 时提交 wake greeting job。
- 已 active 且 session 相同，返回 `hello_ack(started=false)`。
- 已 active 但 session 不同，返回 `session_id_mismatch`。

## 6. audio

音频上行使用两帧：

```text
audio JSON metadata
binary audio
```

规则：

- 必须已有 active session。
- `turn_id` 必填，由设备提供。
- `session_id` 可选；如果提供，必须匹配 active session。
- audio config 必须匹配连接绑定的 `DeviceAudioConfig.input`。
- metadata 被拒绝后，Cloud best-effort drain 紧随的 binary，避免协议流错位。
- `VoicePipeline` 忙时，新 audio 返回 `voice_pipeline_busy`，不排队。

## 7. voice_worker

`voice_worker` 串行处理 wake/audio job。

```text
recv_loop:
  receive device JSON
  -> validate
  -> enqueue voice job
  -> continue recv loop

voice_worker:
  wake/audio job
  -> VoicePipeline
  -> send_chunk(audio_chunk JSON + PCM binary)
```

当前不再在 cloud_new 内维护 turn progress watchdog。

原因：

- 设备侧 `AIService` 已有 45 秒 recv watchdog，负责用户体验收口。
- cloud_new 的 `recv_json(timeout_s=60)` 继续作为连接清理兜底。
- voice worker busy 时暂停 idle timeout，避免长 ASR/Agent/TTS 被 cloud_new 误杀。

## 8. cancel / end

`cancel`：

- 取消当前 wake/audio job。
- 保留 active session。
- 下发 `turn_cancelled`。

`end`：

```json
{
  "type": "end",
  "session_id": "sess_xxx",
  "reason": "device_recv_watchdog_timeout"
}
```

规则：

- `session_id` 必须匹配 active session。
- `reason` 可选，仅记录和辅助排查。
- 合法 `end` 会取消当前 worker job，发送 `session_ended`，然后关闭连接。
- 设备侧 watchdog timeout 使用 `reason="device_recv_watchdog_timeout"`。

## 9. idle timeout

cloud_new idle timeout 只看设备上行 JSON：

```text
60 秒无设备上行 JSON
  -> best-effort session_ended
  -> disconnect(reason="idle_timeout")
  -> close websocket
```

voice worker busy 时，idle timeout 暂停，并用短 tick 继续读取设备消息，保证 `cancel/end` 能及时生效。

## 10. 错误边界

稳定对设备暴露的 error code 包括：

- `expected_connect`
- `device_id_mismatch`
- `unsupported_message_type`
- `invalid_hello`
- `invalid_audio_metadata`
- `audio_binary_missing`
- `session_not_started`
- `session_id_mismatch`
- `voice_pipeline_busy`
- `invalid_cancel`
- `invalid_end`
- `asr_failed`
- `asr_provider_busy`
- `agent_failed`
- `tts_failed`
- `tts_provider_busy`
- `audio_empty_transcript`
- `audio_noise_transcript`
- `audio_normalize_failed`
- `internal_error`

provider 原始异常、模型路径、API key、内部 session key 不下发设备。

## 11. 验收场景

- `connect -> connect_ack`。
- `hello(cold_start_warmup=true) -> session_started -> hello_ack -> wake_greeting -> wake_done`。
- `audio + binary -> transcript -> audio_chunk -> turn_done`。
- `stop/停下` 控制词不进入 Agent/TTS。
- `再见/拜拜` 结束 session。
- `end(reason="device_recv_watchdog_timeout")` 取消 worker 并清理 session。
- idle timeout 60 秒后发送 `disconnect(reason="idle_timeout")`。
- voice worker busy 时第二条 audio 返回 `voice_pipeline_busy`。
