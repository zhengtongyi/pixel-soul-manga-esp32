# 模块索引

模块级文档就近放在源码目录内。本页提供统一入口。

## 顶层组件

| 组件 | 文档 | 职责 |
|---|---|---|
| `main` | [MAIN_MODULE](../main/MAIN_MODULE.md) | ESP-IDF app entry，选择正常 App 或测试入口。 |
| `components/app_application` | [APP_APPLICATION_MODULE](../components/app_application/APP_APPLICATION_MODULE.md) | 页面、按键、Footer 和 AI Session 产品编排。 |
| `components/bsp` | [BSP_MODULE](../components/bsp/BSP_MODULE.md) | 板级 GPIO、I2C、I2S 和硬件资源初始化。 |
| `components/display` | [DISPLAY_MODULE](../components/display/DISPLAY_MODULE.md) | RLCD / LVGL 显示适配。 |
| `components/service` | [SERVICE_MODULE](../components/service/SERVICE_MODULE.md) | 设备基础服务集合。 |
| `components/test` | [TEST_COMPONENT_MODULE](../components/test/TEST_COMPONENT_MODULE.md) | ESP-IDF 设备侧测试入口。 |

## Service 子模块

| 模块 | 文档 | 职责 |
|---|---|---|
| `AudioService` | [AUDIO_SERVICE_MODULE](../components/service/src/audio/AUDIO_SERVICE_MODULE.md) | 音频输入/输出 token 和 codec 资源管理。 |
| `ButtonService` | [BUTTON_SERVICE_MODULE](../components/service/src/button/BUTTON_SERVICE_MODULE.md) | KEY / BOOT 按键事件识别。 |
| `NetworkService` | [NETWORK_SERVICE_MODULE](../components/service/src/network/NETWORK_SERVICE_MODULE.md) | Wi-Fi STA、AP 配网、凭据存储和网络 snapshot。 |
| `Player / TTSPlayer` | [PLAYER_MODULE](../components/service/src/player/PLAYER_MODULE.md) | 下行 PCM 播放。 |
| `Protocol` | [PROTOCOL_MODULE](../components/service/src/protocol/PROTOCOL_MODULE.md) | AI Session JSON 构建和解析。 |
| `SdService` | [SD_SERVICE_MODULE](../components/service/src/sd/SD_SERVICE_MODULE.md) | SD 卡挂载和状态 snapshot。 |
| `SensorService` | [SENSOR_SERVICE_MODULE](../components/service/src/sensor/SENSOR_SERVICE_MODULE.md) | SHTC3 温湿度读取。 |
| `Session` | [SESSION_MODULE](../components/service/src/session/SESSION_MODULE.md) | 设备侧 AI Session owner 和 turn/output 上下文。 |
| `SRService` | [SR_SERVICE_MODULE](../components/service/src/sr/SR_SERVICE_MODULE.md) | WakeNet、Voice Activity 和 AFE PCM 发布。 |
| `sr_ringbuf` | [SR_RINGBUF_MODULE](../components/service/src/sr_ringbuf/SR_RINGBUF_MODULE.md) | ESP-ADF ringbuf 兼容实现。 |
| `TimeService` | [TIME_SERVICE_MODULE](../components/service/src/time/TIME_SERVICE_MODULE.md) | RTC / SNTP / 本地时间 snapshot。 |
| `WebSocketTask` | [WEBSOCKET_TASK_MODULE](../components/service/src/websocket/WEBSOCKET_TASK_MODULE.md) | WebSocket text/binary IO pump。 |

## 阅读建议

1. 先读 [系统架构](ARCHITECTURE.md)。
2. 需要理解端云链路时，读 `Session -> Protocol -> WebSocketTask -> SRService -> TTSPlayer`。
3. 需要理解产品行为时，读 `AppApplication -> ButtonService -> Session/SRService`。
4. 需要理解硬件初始化时，读 `BSP -> Display/Audio/Sensor/Time`。

