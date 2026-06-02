# Service 组件说明

## 组件定位

`components/service` 是设备基础能力集合。它把网络、按键、音频、语音识别、会话协议、播放、传感器、时间、SD 等能力封装为 App 可组合的 Service。

Service 层负责维护内部状态和任务，但不直接渲染 UI，不决定页面切换，也不写产品文案。

## 子模块

| 模块 | 说明 |
|---|---|
| `AudioService` | 音频输入/输出 token 和 codec 资源管理。 |
| `ButtonService` | KEY / BOOT 事件识别和回调。 |
| `NetworkService` | Wi-Fi STA、AP 配网、凭据存储和网络 snapshot。 |
| `Protocol` | AI Session JSON 构建和解析。 |
| `Session` | AI Session owner，维护 session/turn/output 状态。 |
| `SRService` | WakeNet、Voice Activity 和 AFE PCM 发布。 |
| `TTSPlayer` | 从下行 ringbuf 播放 PCM。 |
| `WebSocketTask` | WebSocket text/binary frame IO pump。 |
| `SensorService` | SHTC3 温湿度读取。 |
| `TimeService` | RTC / SNTP / 本地时间 snapshot。 |
| `SdService` | SD 卡挂载和状态 snapshot。 |
| `sr_ringbuf` | ESP-ADF ringbuf 兼容实现。 |

## 依赖规则

```text
Application -> Service -> Driver/HAL -> BSP
```

Service 不应依赖 App 或 UI。Service 之间可以组合，但应保持明确 owner：

- `Session` 组合 `Protocol / WebSocketTask / TTSPlayer / SR publish adapter`。
- `SRService` 使用 `AudioService` input。
- `TTSPlayer` 使用 `AudioService` output。
- `NetworkService` 只提供网络状态，不直接启动 AI Session。

## 阅读入口

统一索引见 [docs/MODULES.md](../../docs/MODULES.md)。

