# 系统架构

Pixel Soul Manga ESP32 是运行在 ESP32-S3 上的 400x300 1bit 黑白反射屏桌面 AI 宠物终端。设备侧目标是稳定承载 UI、按键、传感器、音频、唤醒词、WebSocket IO 和 AI Session 设备状态机；云端负责 ASR、Agent、TTS 和 provider runtime。

## 分层

```text
Application
  -> Service
  -> Driver / HAL
  -> BSP
  -> ESP-IDF / Hardware
```

```mermaid
flowchart TD
    subgraph APP["Application"]
        APP_CORE["AppCore\n页面、按键、Footer、AI 编排"]
        APP_AI_RUNTIME["AppAIRuntime\nAI Runtime 适配"]
        APP_UI["App UI\nHome/Game/Info/Footer"]
    end

    subgraph SERVICE["Service"]
        BUTTON["ButtonService"]
        NETWORK["NetworkService"]
        SENSOR["SensorService"]
        TIME["TimeService"]
        AUDIO["AudioService"]
        SR["SRService"]
        SESSION["Session"]
        PROTOCOL["Protocol"]
        WS["WebSocketTask"]
        PLAYER["TTSPlayer"]
        SD["SdService"]
    end

    subgraph DRIVER["Driver / HAL"]
        DISPLAY["display / LVGL"]
        CODEC["audio codec"]
        SENSOR_DRV["SHTC3 / PCF85063"]
    end

    subgraph BSP["BSP"]
        BOARD["board init"]
        I2C["I2C"]
        I2S["I2S"]
        GPIO["GPIO"]
    end

    APP_CORE --> APP_AI_RUNTIME
    APP_CORE --> APP_UI
    APP_CORE --> BUTTON
    APP_CORE --> NETWORK
    APP_CORE --> SENSOR
    APP_CORE --> TIME
    APP_CORE --> SD
    APP_AI_RUNTIME --> SR
    APP_AI_RUNTIME --> SESSION
    SESSION --> PROTOCOL
    SESSION --> WS
    SESSION --> PLAYER
    SR --> AUDIO
    PLAYER --> AUDIO
    AUDIO --> CODEC
    APP_UI --> DISPLAY
    SENSOR --> SENSOR_DRV
    TIME --> SENSOR_DRV
    CODEC --> I2S
    SENSOR_DRV --> I2C
    DISPLAY --> GPIO
    BOARD --> GPIO
    BOARD --> I2C
    BOARD --> I2S
```

## 依赖规则

允许方向：

```text
Application -> Service -> Driver/HAL -> BSP -> ESP-IDF
```

禁止或避免：

```text
Service -> Application
Driver -> Service
BSP -> Driver / Service / Application
Application -> BSP
Application -> Driver
```

关键边界：

- App 层决定页面、按键和产品语义。
- Service 层提供可组合能力，不直接操作页面。
- `SRService` 只提供 WakeNet、Voice Activity 和 AFE PCM 发布。
- `WebSocketTask` 只提供 text/binary frame IO pump。
- `Protocol` 只构建和解析 JSON，不维护 session/turn 状态。
- `Session` 是设备侧 AI Session owner，维护 session/turn/output 上下文。

## 启动流程

```text
app_main()
  -> BSP 初始化
  -> Display / LVGL 初始化
  -> AppCore 初始化
  -> Sensor / Time / SD / Audio / Network / Button 初始化
  -> AppAIRuntime 初始化
       -> 创建上下行 audio ringbuf
       -> 启动 SRService
  -> 渲染 Home
  -> 启动 Sensor / Time / Network 后台任务
  -> AppEvent 主循环
```

所有外部回调统一投递 `AppEvent`，由 `AppCore` 串行消费。

## 页面和按键

主页面：

```text
Home -> Game -> Info -> Home
```

按键语义：

| 输入 | 行为 |
|---|---|
| `BOOT_KEY` 单击 | 下一页 |
| `BOOT_KEY` 双击 | 回 Home |
| `BOOT_KEY` 长按 | AI inactive 时显示唤醒提示；AI active 或连接中时停止 Session |
| `KEY` Game 页单击/长按 | 计分 / 连击 |
| `KEY` AI Speaking 中单击 | 本地停止当前 TTS 输出，发送 `turn_terminate`，回 `LISTENING` |
| `KEY` Info 页超长按 | 重置 Wi-Fi 凭据并进入配网 |

## AI Session 链路

```text
BOOT long press
  -> Footer 显示 请说：你好，小智
  -> 不创建 Session

SR WakeNet hit
  -> AppAIRuntime start
  -> Session start
  -> WebSocketTask connect
  -> session_start
  -> session_start_ack
  -> wake_start
  -> Session LISTENING
```

上行音频：

```text
AudioService input
  -> SRService AFE
  -> Wake Detect
  -> Voice Activity
  -> audio_publish_enabled=true 时写 audio_tx_ringbuf
  -> WebSocketTask binary input PCM
```

下行音频：

```text
WebSocketTask binary output PCM
  -> audio_rx_ringbuf
  -> TTSPlayer
  -> AudioService output
  -> codec / speaker
```

状态主线：

```text
IDLE
  -> LISTENING after session_start_ack + wake_start
  -> THINKING on turn_new(text non-empty)
  -> SPEAKING on output_text
  -> LISTENING after turn_done + local playback drained
  -> IDLE on session_close / user_exit / local stop
```

`turn_new` 是强边界。新 turn 到达时，设备停止接收旧 output context，丢弃旧 turn 的迟到 `output_text`、binary PCM 和 `turn_done`。

## 播放期打断

当前设备侧默认使用协议级 turn 终止，同时保证本地 UX 立即停播：

```text
KEY press down / single click while SPEAKING
  -> session_terminate_turn("key_click")
  -> 清空本地下行 PCM
  -> 关闭旧 turn 下行 gate
  -> 发送 turn_terminate(reason="key_click")
  -> 回 LISTENING
```

设备不等待 `turn_terminate_ack` 才停止播放；ACK 只表示云端已接收并使当前 turn 失效。BOOT 长按退出整个 AI Session，仍走 `session_close(reason="user_exit")`。

## 错误处理

设备侧优先保证基础 UI 可用。

| 错误 | 策略 |
|---|---|
| Wi-Fi 断开 | Info 显示 offline/setup 状态 |
| 传感器读取失败 | 显示 `N/A`，不阻塞 Home |
| 时间未同步 | 使用 RTC/系统时间或无效时间显示 |
| WebSocket close/error | Session 收口，Footer 回默认或错误提示 |
| `server_busy` retryable | Session 保持 active，投影为可恢复 busy |
| 协议解析错误 | Session 进入 ERROR 并关闭本地管道 |
| 音频播放失败 | 停止播放并保持系统运行 |
| 显示刷新压力 | 允许跳帧或日志，避免触发整机重启 |
