# Pixel Soul Manga ESP32 - Technical Design

## 1. 文档目标

本文档描述当前设备侧固件的模块边界和运行链路。它只定义到模块层级，不规定具体函数接口。

当前阶段的重点是：

- 保持 Home / Game / Info 三主页面可运行。
- 保持 Button、Network、Sensor、Time、Audio、SR、WebSocketTask 等基础服务边界清晰。
- 保持 WebSocket IO 与业务协议解耦。
- 避免 App 层直接访问底层硬件、SR 内部对象或 WebSocket transport。

## 2. 当前产品技术目标

Pixel Soul Manga ESP32 是运行在 ESP32-S3 上的 400x300 1bit 黑白反射屏桌面宠物终端。

当前固件能力包括：

1. 启动后进入 Home 页面。
2. 通过 BOOT / KEY 按键完成页面和业务交互。
3. 展示 Wi-Fi、IP、传感器、SD、音频和网络推导状态。
4. 采集音频并提供 WakeNet / AFE 后 mono PCM stream。
5. 提供独立 WebSocketTask，负责 text / binary frame 的收发和 close/error 事件投递。
6. 保留设备侧协议文档和 WebSocketTask 测试入口，为后续会话业务模块接入打基础。

## 3. 总体软件架构

```text
Application Layer
        ↓
Service Layer
        ↓
HAL / Driver Layer
        ↓
BSP Layer
        ↓
ESP-IDF / Hardware
```

```mermaid
flowchart TD
    subgraph APP["Application Layer"]
        APP_CORE["app_core\n启动和事件调度"]
        INPUT["app_input_policy\n按键语义"]
        DATA["app_data_flow\nService snapshot 投影"]
        PAGE["app_page_manager\n页面切换"]
        HOME["Home Page"]
        GAME["Game Page"]
        INFO["Info Page"]
    end

    subgraph SERVICE["Service Layer"]
        BUTTON["button_service"]
        NETWORK["network_service"]
        SENSOR["sensor_service"]
        TIME["time_service"]
        AUDIO["audio_service"]
        SR["sr_service"]
        WS["websocket_task"]
        SD["sd_service"]
    end

    subgraph DRIVER["HAL / Driver Layer"]
        DISPLAY["display / LVGL"]
        AUDIO_IO["audio input/output"]
        SENSOR_DRV["sensor driver"]
    end

    subgraph BSP["BSP Layer"]
        BSP_BOARD["board init"]
        BSP_AUDIO["I2S / codec"]
        BSP_DISPLAY["RLCD / SPI"]
        BSP_I2C["I2C"]
    end

    BUTTON --> APP_CORE
    APP_CORE --> INPUT
    APP_CORE --> PAGE
    APP_CORE --> DATA
    INPUT --> PAGE
    DATA --> HOME
    DATA --> INFO
    PAGE --> HOME
    PAGE --> GAME
    PAGE --> INFO

    NETWORK --> DATA
    SENSOR --> DATA
    TIME --> DATA
    AUDIO --> DATA
    SD --> DATA

    SR --> AUDIO
    WS --> APP_CORE

    AUDIO --> AUDIO_IO
    SENSOR --> SENSOR_DRV
    DISPLAY --> BSP_DISPLAY
    AUDIO_IO --> BSP_AUDIO
    SENSOR_DRV --> BSP_I2C
    BSP_BOARD --> BSP_AUDIO
    BSP_BOARD --> BSP_DISPLAY
```

## 4. 分层职责

### 4.1 BSP Layer

BSP 层负责板级初始化和引脚/总线差异屏蔽。

| 模块 | 职责 |
| --- | --- |
| `bsp_board` | 板级统一初始化 |
| `bsp_i2c` | I2C 总线初始化 |
| `bsp_spi` | SPI 总线初始化 |
| `bsp_audio` | I2S、codec、mic、speaker 相关初始化 |
| `bsp_display` | 屏幕、背光和显示引脚初始化 |

BSP 不处理业务逻辑，不依赖 Service 或 Application。

### 4.2 HAL / Driver Layer

Driver 层把具体硬件能力收口为稳定外设接口。

| 模块 | 职责 |
| --- | --- |
| `display` | RLCD / LVGL 显示适配 |
| `audio_input` | 麦克风采集 |
| `audio_output` | 扬声器播放 |
| `sensor_driver` | 温湿度传感器读取 |

Driver 不知道页面、宠物、网络状态或会话业务。

### 4.3 Service Layer

Service 层向 App 提供可组合的基础能力。

| 模块 | 职责 |
| --- | --- |
| `button_service` | BOOT / KEY 事件识别和回调 |
| `network_service` | Wi-Fi、IP、配网状态和网络 snapshot |
| `sensor_service` | 温湿度读取和缓存 |
| `time_service` | SNTP / 本地时间 snapshot |
| `audio_service` | 音频输入/输出 token 与状态管理 |
| `sr_service` | WakeNet 事件和 AFE mono PCM stream source |
| `websocket_task` | WebSocket text/binary IO pump |
| `sd_service` | SD 卡状态 snapshot |

Service 可以维护内部状态和任务，但不直接操作 UI。

### 4.4 Application Layer

Application 层负责页面、事件调度和产品语义。

| 模块 | 职责 |
| --- | --- |
| `app_core` | 初始化 App 依赖并调度 AppEvent |
| `app_event_bus` | 轻量事件队列 |
| `app_input_policy` | BOOT / KEY 产品语义 |
| `app_data_flow` | Service snapshot 到页面 ViewModel 的投影 |
| `app_page_manager` | Home / Game / Info 切换和刷新入口 |
| `app_home_page` | Home 页面渲染 |
| `app_game_page` | Game 页面渲染和计分展示 |
| `app_info_page` | Info 页面状态展示 |

App 层可以依赖 Service，但不直接访问 BSP、底层 driver、SR 内部对象或 WebSocket transport。

## 5. 模块依赖规则

正确依赖方向：

```text
Application → Service → HAL / Driver → BSP → ESP-IDF
```

禁止或避免的方向：

```text
Service → Application       禁止
Driver → Service            禁止
BSP → Driver / Service / APP 禁止
Application → BSP           原则上禁止
Application → Driver        原则上避免
```

正确示例：

```text
app_info_page ← app_data_flow ← network_service
app_home_page ← app_data_flow ← time_service / sensor_service
sr_service → audio_service → audio_input → bsp_audio
websocket_task → esp_transport_ws
```

不推荐示例：

```text
app_info_page → sensor_driver
app_home_page → bsp_i2c
sr_service → app_page_manager
websocket_task → app_info_page
```

## 6. 系统启动流程

```mermaid
flowchart TD
    START["app_main()"] --> BSP["BSP 初始化"]
    BSP --> DISPLAY["DisplayService / LVGL 初始化"]
    DISPLAY --> PAGE["AppCore 页面状态初始化"]
    PAGE --> AUDIO["AudioService 初始化"]
    AUDIO --> NETWORK["NetworkService 初始化"]
    NETWORK --> BUTTON["ButtonService 初始化"]
    BUTTON --> SENSOR["SensorService 启动"]
    SENSOR --> TIME["TimeService 启动"]
    TIME --> HOME["进入 Home"]
    HOME --> LOOP["AppEvent 主循环"]
```

默认 App 不启动会话业务模块，不连接云端。WebSocketTask 只在测试入口或后续业务模块显式创建后运行。

## 7. 当前交互逻辑

### 7.1 BOOT

| 操作 | 行为 |
| --- | --- |
| 单击 | 切到下一页 |
| 双击 | 回到 Home |
| 长按 | AI inactive 时启动 Session；AI active 时停止 Session |

### 7.2 KEY

| 场景 | 行为 |
| --- | --- |
| Game 页 | 计分 |
| Info 页超长按 | 进入配网 |
| 其他场景 | 按当前页面策略处理或忽略 |

## 8. 数据流

```mermaid
flowchart LR
    NETWORK["network_service"] --> DATA["app_data_flow"]
    SENSOR["sensor_service"] --> DATA
    TIME["time_service"] --> DATA
    AUDIO["audio_service"] --> DATA
    SD["sd_service"] --> DATA

    DATA --> STATUS["Status ViewModel"]
    DATA --> HOME["Home ViewModel"]
    DATA --> INFO["Info ViewModel"]

    STATUS --> PAGE["app_page_manager"]
    HOME --> HOME_PAGE["app_home_page"]
    INFO --> INFO_PAGE["app_info_page"]
```

Info 页的 AI 显示文本当前由网络状态推导：

| 条件 | 显示 |
| --- | --- |
| 网络已连接并有 IP | `Ready` |
| 正在或需要配网 | `Setup Wi-Fi` |
| 其他 | `Offline` |

## 9. 音频与 SR 链路

```text
Mic → I2S → audio_input → audio_service → sr_service → AFE mono PCM stream
```

`audio_service` 负责输入/输出 token 管理，避免多个模块同时抢占 I2S/codec。

`sr_service` 负责：

- 启动和停止 ESP-SR AFE。
- 获取 WakeNet 事件。
- 提供 AFE 后 16kHz mono PCM stream。

`sr_service` 不负责：

- 创建云端会话。
- 操作 WebSocket。
- 判断 stop intent。
- 更新页面或 Footer。

## 10. WebSocketTask 链路

WebSocketTask 是独立 WebSocket IO pump。

```text
external controller
  -> websocket_task_notify_connect()
  -> websocket_task_send_json()
  -> WebSocket connected 后默认读取 audio_tx_ringbuf
  -> audio_tx_ringbuf bytes
  -> WebSocket text/binary frames
```

接收链路：

```text
WebSocket text frame   -> rx_queue WEBSOCKET_RX_JSON
WebSocket binary frame -> audio_rx_ringbuf
WebSocket close        -> rx_queue WEBSOCKET_RX_CLOSED
WebSocket error        -> rx_queue WEBSOCKET_RX_ERROR
```

WebSocketTask 不做：

- 业务 JSON 解析。
- 会话生命周期策略。
- 自动重连策略。
- VAD / endpointing / stop intent。
- UI 状态投影。

## 11. 任务模型

当前固件可能包含以下任务：

| 任务 | 职责 |
| --- | --- |
| Main Task | 系统初始化 |
| LVGL Task | UI tick、render、flush |
| Network Task | Wi-Fi / IP / 配网状态维护 |
| Sensor Task | 周期读取温湿度 |
| Time Task | SNTP / 本地时间维护 |
| Audio Input Task | 麦克风采集 |
| Audio Output Task | 扬声器播放 |
| SR Feed Task | AudioService 输入送入 AFE |
| SR Detect Task | 读取 AFE 输出、生成 wake event、写 stream |
| WebSocketTask | WebSocket text/binary 收发 |

## 12. 错误处理策略

系统应优先保证基础 UI 可用。

| 错误 | 处理策略 |
| --- | --- |
| Wi-Fi 断开 | Info 显示 Offline |
| 配网中或需配网 | Info 显示 Setup Wi-Fi |
| 传感器读取失败 | 显示 N/A，不影响 Home |
| 时间未同步 | 使用默认时间段或无效时间显示 |
| 音频输入失败 | Audio/SR 返回错误，上层决定是否重试 |
| 音频输出失败 | 停止播放，系统继续运行 |
| WebSocket close | 投递 closed 事件，回到 disconnected |
| WebSocket error | 投递 error 事件，回到 disconnected |
| 显示刷新失败 | 优先日志和跳帧，避免业务场景触发整机重启 |

## 13. 后续开发建议

后续如果重新接入云端会话业务，应新增独立业务模块来组合：

```text
SRService wake/stream
AudioService playback
WebSocketTask text/binary IO
App data projection
```

该业务模块应只依赖公开接口，不应重新引入已删除的旧实现或让 App 页面直接处理 WebSocket frame。

## 14. 总结

当前项目采用：

```text
Application → Service → HAL / Driver → BSP → ESP-IDF
```

核心边界是：

- Application 组合 Service，负责页面和产品语义。
- Service 提供可复用基础能力。
- SRService 只提供 WakeNet 和 AFE stream。
- WebSocketTask 只提供 WebSocket IO pump。
- 云端会话业务留给后续独立模块实现，不混入 App 页面、SR 或 WebSocketTask。
