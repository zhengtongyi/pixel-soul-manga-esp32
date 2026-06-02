# sr_ringbuf 模块说明

## 模块定位

`sr_ringbuf` 是设备侧音频上下行使用的 ring buffer 兼容实现。它来自 ESP-ADF 风格 API，用于在 SR、WebSocketTask、TTSPlayer 等任务之间搬运 PCM。

## 文件边界

```text
components/service/src/sr_ringbuf/
  ringbuf.c / ringbuf.h
  lock.c / lock.h
  EspAudioAlloc.c / EspAudioAlloc.h
```

## 使用场景

```text
SRService -> audio_tx_ringbuf -> WebSocketTask -> cloud
cloud -> WebSocketTask -> audio_rx_ringbuf -> TTSPlayer
```

## 边界

`sr_ringbuf` 只负责字节队列和同步原语，不负责：

- 判断 PCM 属于哪个 session 或 turn。
- 清理旧 output context。
- 解析 WebSocket frame。
- 启停 SR 或播放。
- 决定 audio publish 是否允许。

这些业务由 `Session`、`WebSocketTask`、`SRService` 和 `TTSPlayer` 分别处理。

## 维护原则

- 不在 ringbuf 内加入 AI Session 语义。
- 不在 ringbuf 内识别音频格式。
- reset/clear 的调用时机由 owner 决定。
- 修改该模块后重点回归 WebSocketTask、SRService、TTSPlayer 和 Session smoke。

