# Gateway 业务需求

本文只定义 Gateway 的入口职责。单设备连接接管后的业务收发，见 [DeviceSession 业务需求](./device_session_业务需求.md)。

```text
ESP32 Device
  -> Gateway accept/connect
    -> DeviceSession owns websocket
      -> VoicePipeline
```

## 1. 模块定位

Gateway 是设备连接入口，不是业务消息中转层。

Gateway 负责：

1. 接收新的 WebSocket 连接。
2. 读取第一条 `connect` JSON。
3. 校验 `device_id` 和 `audio_config`。
4. 创建 `DeviceSession` 并绑定当前 WebSocket transport。
5. 将 `connect` 交给 `DeviceSession.run(connect)`。
6. `run()` 返回后，从运行期 dict 移除该 `device_id`。

Gateway 不负责：

1. 不处理 `hello / audio / end`。
2. 不直接调用 ASR / Agent / TTS provider。
3. 不执行 `pre_agent_router`。
4. 不生成 `session_id / turn_id / agent_session_key`。
5. 不保存聊天历史、长期记忆或 provider key。
6. 不做输出 buffer、强实时取消或跨设备复杂调度。
7. 不做 CSV 设备记忆；只服务当前进程内连接。

## 2. connect 握手

`connect` 是 Gateway 唯一必须理解的设备业务消息。它表示设备尝试建立 Cloud 连接，并携带本次连接的设备身份和音频能力；它不启动 AI session，也不代表注册设备。

```json
{
  "type": "connect",
  "device_id": "device_aabbccddeeff",
  "audio_config": {
    "input_audio_format": "pcm_s16le",
    "output_audio_format": "pcm_s16le",
    "sample_rate": 16000,
    "channels": 1,
    "bits_per_sample": 16
  }
}
```

处理流程：

```text
websocket connected
  -> Gateway read connect
  -> validate device_id/audio_config
  -> create DeviceSession(device_id, audio_config, websocket transport)
  -> await DeviceSession.run(connect)
  -> cleanup sessions[device_id]
```

## 3. 音频配置校验

Gateway 创建 `DeviceSession` 前校验：

1. `input_audio_format` 只支持 `wav` 或 `pcm_s16le`。
2. `output_audio_format` 只支持 `pcm_s16le`。
3. `sample_rate / channels / bits_per_sample` 必须是正整数。
4. 当前推荐输出固定为 `16000Hz / mono / 16-bit`。

不支持配置时，Gateway 直接下发协议 error 并关闭连接，不创建 `DeviceSession`。

## 4. 连接生命周期

MVP 规则：

1. Cloud 不持久记录设备；`device_id` 只用于当前进程内连接映射。
2. 同一 `device_id` 对应的 `DeviceSession` 仍存在时，MVP 可复用该对象或先关闭旧连接后替换，具体以实现时最简单可维护为准。
3. `DeviceSession.run()` 返回表示该设备连接已经结束。
4. Gateway 在 `finally` 中移除 `sessions[device_id]`。
5. Gateway 不恢复旧 active session，不保存跨进程状态。

## 5. 后续可选

1. 设备认证。
2. CSV 或数据库保存已知 `device_id`，仅在真实需要设备记忆时再加。
3. 同一 `device_id` 多连接冲突策略细化。
4. 连接级限流和 IP 黑名单。
