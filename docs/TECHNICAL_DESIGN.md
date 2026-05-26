# Pixel Soul Manga ESP32 - Technical Design

## 1. 文档目标

本文档用于描述 Pixel Soul Manga ESP32 项目的整体技术设计，重点说明：

- 项目的软件架构分层
- 各层模块与职责边界
- 核心业务逻辑
- 系统数据流
- 音频与 AI 交互链路
- UI 与系统状态之间的关系

本文档只定义到**模块层级**，不强制规定具体函数接口。各模块可以根据开发阶段自行定义 `.h/.c` 接口，但必须遵守本文档中的分层职责和依赖方向。

---

## 2. 产品技术目标

Pixel Soul Manga ESP32 是一个运行在 ESP32 设备上的像素漫画风 AI 桌宠系统。

系统核心能力包括：

1. 启动后进入桌宠主页。
2. 根据系统状态、时间、传感器数据切换宠物表现。
3. 显示 Wi-Fi、IP、传感器、AI 服务等设备信息。
4. 支持语音输入、唤醒、云端 ASR / LLM / TTS。
5. 支持全局 AI Footer 状态显示。
6. 支持后续模块化扩展，例如更多页面、更多宠物状态、更多 AI 能力。

整体设计目标是：

> 将硬件访问、基础能力、业务调度、UI 展示分离，方便后续按模块持续开发。

---

## 3. 总体软件架构

项目采用典型嵌入式分层架构：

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

### 3.1 架构总览图

```mermaid
flowchart TD
    subgraph APP["Application Layer 应用层"]
        APP_HOME["app_home_page<br/>首页 / 宠物显示"]
        APP_GAME["app_game_page<br/>计分 / 页面业务"]
        APP_INFO["app_info_page<br/>系统信息页"]
        APP_CORE["AppApplication / app_core<br/>事件调度"]
        APP_FLOW["app_ai_flow<br/>AI 模式 / Footer 编排"]
        APP_DATA["app_data_flow<br/>Service snapshot 投影"]
        PAGE_MANAGER["app_page_manager<br/>页面切换管理"]
        FOOTER["AI Footer<br/>AI 状态展示"]
    end

    subgraph SERVICE["Service Layer 基础服务层"]
        WIFI["wifi_service<br/>Wi-Fi / IP 状态"]
        TIME["time_service<br/>系统时间 / SNTP"]
        SENSOR["sensor_service<br/>温湿度数据"]
        AUDIO["audio_service<br/>音频输入/输出链路"]
        SR["sr_service<br/>WakeNet / AFE mono PCM stream"]
        AI["ai_service<br/>session / stream / playback owner"]
        STORAGE["storage_service<br/>配置 / 持久化"]
        BUTTON["button_service<br/>按键事件"]
        NETWORK["network_service<br/>网络连接 / 配网"]
    end

    subgraph HAL["HAL / Driver Layer 外设驱动层"]
        AUDIO_IN["audio_input<br/>麦克风采集"]
        AUDIO_OUT["audio_output<br/>扬声器播放"]
        DISPLAY["display_driver<br/>屏幕 / LVGL 适配"]
        TOUCH["button_or_touch_driver<br/>按键 / 触摸"]
        SENSOR_DRV["sensor_driver<br/>温湿度传感器"]
    end

    subgraph BSP["BSP Layer 板级支持层"]
        BSP_BOARD["bsp_board<br/>板级初始化"]
        BSP_I2C["bsp_i2c<br/>I2C 总线"]
        BSP_SPI["bsp_spi<br/>SPI 总线"]
        BSP_AUDIO["bsp_audio<br/>音频引脚 / I2S"]
        BSP_DISPLAY["bsp_display<br/>屏幕引脚 / 背光"]
    end

    BUTTON --> APP_CORE
    WIFI --> APP_DATA
    NETWORK --> APP_DATA
    TIME --> APP_DATA
    SENSOR --> APP_DATA
    AUDIO --> APP_DATA
    AI --> APP_CORE
    APP_CORE --> PAGE_MANAGER
    APP_CORE --> APP_FLOW
    APP_CORE --> APP_DATA
    PAGE_MANAGER --> APP_HOME
    PAGE_MANAGER --> APP_GAME
    PAGE_MANAGER --> APP_INFO
    APP_DATA --> APP_HOME
    APP_DATA --> APP_INFO
    APP_FLOW --> FOOTER
    APP_FLOW --> AI
    AI --> SR
    AI --> AUDIO
    SR --> AUDIO
    AUDIO --> AUDIO_IN
    AUDIO --> AUDIO_OUT
    SENSOR --> SENSOR_DRV
    TIME --> WIFI
    NETWORK --> WIFI
    WIFI --> BSP_BOARD

    AUDIO_IN --> BSP_AUDIO
    AUDIO_OUT --> BSP_AUDIO
    DISPLAY --> BSP_DISPLAY
    TOUCH --> BSP_BOARD
    SENSOR_DRV --> BSP_I2C

    BSP_AUDIO --> ESPIDF["ESP-IDF / Hardware"]
    BSP_DISPLAY --> ESPIDF
    BSP_I2C --> ESPIDF
    BSP_SPI --> ESPIDF
    BSP_BOARD --> ESPIDF
```

---

## 4. 分层职责

## 4.1 BSP Layer：板级支持层

BSP 层负责屏蔽具体开发板差异。

### 职责

- 定义板级引脚
- 初始化 I2C / SPI / I2S 等总线
- 初始化屏幕、背光、音频相关硬件
- 封装板型差异
- 向上层提供稳定的板级初始化能力

### 典型模块

| 模块 | 职责 |
|---|---|
| `bsp_board` | 板级统一初始化 |
| `bsp_i2c` | I2C 总线初始化与访问封装 |
| `bsp_spi` | SPI 总线初始化与访问封装 |
| `bsp_display` | 屏幕、背光、显示引脚初始化 |
| `bsp_audio` | I2S、麦克风、功放、扬声器相关初始化 |

### 设计原则

- BSP 不处理业务逻辑。
- BSP 不直接依赖 Service 或 Application。
- BSP 只面向硬件和 ESP-IDF。

---

## 4.2 HAL / Driver Layer：外设驱动层

HAL / Driver 层负责将具体硬件能力抽象为稳定的外设接口。

### 职责

- 屏幕显示驱动
- 麦克风输入驱动
- 扬声器输出驱动
- 温湿度传感器驱动
- 按键 / 触摸输入驱动

### 典型模块

| 模块 | 职责 |
|---|---|
| `display_driver` | 屏幕显示、LVGL 显示适配 |
| `audio_input` | 麦克风音频采集 |
| `audio_output` | 扬声器音频播放 |
| `sensor_driver` | 温湿度传感器底层读取 |
| `button_or_touch_driver` | 用户输入事件读取 |

### 设计原则

- Driver 只关心外设，不关心产品业务。
- Driver 不知道“宠物”“聊天”“AI 状态”等概念。
- Driver 可被 Service 复用。

---

## 4.3 Service Layer：基础功能服务层

Service 层负责向应用层提供稳定的基础能力。

Service 是项目后续模块化开发的核心边界。

### 职责

- 管理 Wi-Fi 状态
- 管理系统时间
- 管理传感器数据
- 管理音频输入/输出链路
- 管理 WakeNet 唤醒事件与 AFE 后 mono PCM stream
- 管理云端 AI 会话、WebSocket、播放和超时收口
- 管理配置和持久化数据

### 典型模块

| 模块 | 职责 |
|---|---|
| `wifi_service` | Wi-Fi 连接状态、IP 地址、网络可用性 |
| `time_service` | SNTP 同步、本地时间、时间段判断 |
| `sensor_service` | 温湿度数据读取、缓存、状态判断 |
| `audio_service` | 音频输入/输出链路统一管理 |
| `sr_service` | WakeNet 事件与 AFE mono PCM stream source |
| `ai_service` | AI session / turn / WebSocket / playback / watchdog owner |
| `storage_service` | NVS 配置、用户偏好、持久化数据 |

### 设计原则

- Service 不直接操作 UI。
- Service 可以维护状态。
- Service 可以内部创建任务。
- Service 对 APP 层暴露能力，而不是暴露硬件细节。
- Service 不依赖具体页面。

---

## 4.4 Application Layer：应用层

Application 层负责产品逻辑、页面调度和用户体验。

### 职责

- 主页 UI 展示
- Game 页业务与 UI 展示
- 信息页 UI 展示
- AI Footer 状态展示
- Home 宠物时段图和运行状态投影
- BOOT / KEY 按键产品语义编排
- 组合多个 Service 完成业务逻辑

### 典型模块

| 模块 | 职责 |
|---|---|
| `app_home_page` | 首页布局、宠物图像、状态显示 |
| `app_game_page` | Game 页计分展示和交互反馈 |
| `app_info_page` | Wi-Fi / IP / Sensor / AI 状态展示 |
| `app_page_manager` | Home / Game / Info 页面切换和页面刷新收口 |
| `app_data_flow` | Service snapshot 到 Home / Info / Status ViewModel 的投影 |
| `app_ai_flow` | AI active 开关和 AI Footer 状态编排 |
| `app_input_policy` | BOOT / KEY 的产品语义分发 |

### 设计原则

- APP 层可以依赖 Service。
- APP 层不直接访问 BSP。
- APP 层不直接访问硬件 Driver，除非是极简单的 UI 适配场景。
- APP 层负责编排，不负责底层能力实现。

---

## 5. 模块依赖规则

### 5.1 正确依赖方向

```text
Application → Service → HAL / Driver → BSP → ESP-IDF
```

### 5.2 禁止依赖方向

```text
Service → Application       禁止
Driver → Service            禁止
BSP → Driver / Service / APP 禁止
APP → BSP                   原则上禁止
APP → Driver                原则上避免
```

### 5.3 示例

正确：

```text
app_info_page → wifi_service → ESP-IDF Wi-Fi
app_info_page → sensor_service → sensor_driver → bsp_i2c
app_ai_flow → ai_service → sr_service → audio_service → audio_input → bsp_audio
ai_service → audio_service → audio_output → bsp_audio
```

不推荐：

```text
app_info_page → sensor_driver
app_home_page → bsp_i2c
sensor_driver → app_home_page
audio_output → app_ai_flow
sr_service → app_ai_flow
```

---

## 6. 当前建议模块划分

## 6.1 Application Modules

| 模块 | 说明 |
|---|---|
| `app_home_page` | 首页 UI，显示宠物、时间状态、基础状态 |
| `app_game_page` | Game 页 UI，显示计分和页面反馈 |
| `app_info_page` | 信息页，显示 Wi-Fi、IP、Sensor、AI 状态 |
| `app_page_manager` | Home / Game / Info 页面切换管理 |
| `app_data_flow` | 将 Service snapshot 投影为 Status / Home / Info ViewModel |
| `app_ai_flow` | AI 模式开关和 AI Footer 状态编排 |
| `app_input_policy` | BOOT / KEY 按键语义分发 |

---

## 6.2 Service Modules

| 模块 | 说明 |
|---|---|
| `wifi_service` | 管理 Wi-Fi 连接、IP、网络状态 |
| `time_service` | 管理 SNTP、本地时间、时间段判断 |
| `sensor_service` | 管理温湿度读取、缓存、异常状态 |
| `audio_service` | 管理音频输入链路和输出链路 |
| `sr_service` | 提供 WakeNet 事件和 AFE mono PCM stream |
| `ai_service` | 管理 session/turn/stream/ws/playback/watchdog |
| `storage_service` | 管理 NVS 配置和资源配置 |
| `event_service` | 可选，用于模块间事件分发 |

---

## 6.3 HAL / Driver Modules

| 模块 | 说明 |
|---|---|
| `audio_input` | 麦克风采集 |
| `audio_output` | 扬声器播放 |
| `display_driver` | 屏幕显示适配 |
| `sensor_driver` | 温湿度传感器读取 |
| `button_driver` / `touch_driver` | 用户输入读取 |

---

## 6.4 BSP Modules

| 模块 | 说明 |
|---|---|
| `bsp_board` | 板级初始化入口 |
| `bsp_audio` | I2S、Codec、Mic、Speaker 初始化 |
| `bsp_display` | 屏幕、背光初始化 |
| `bsp_i2c` | I2C 初始化 |
| `bsp_spi` | SPI 初始化 |

---

## 7. 系统启动流程

系统启动时应按从底层到上层的顺序初始化。

```mermaid
flowchart TD
    START["app_main()"] --> BSP_INIT["BSP 初始化<br/>board / i2c / spi / display / audio"]
    BSP_INIT --> DRIVER_INIT["Driver 初始化<br/>display / sensor / audio io"]
    DRIVER_INIT --> SERVICE_INIT["Service 初始化<br/>wifi / time / sensor / audio / ai"]
    SERVICE_INIT --> UI_INIT["UI 初始化<br/>LVGL / PageManager"]
    UI_INIT --> HOME_PAGE["进入 Home Page"]
    HOME_PAGE --> RUNTIME["运行主循环 / 任务调度"]
```

### 启动阶段说明

1. `app_main()` 作为系统入口。
2. 首先初始化 BSP，保证硬件基础可用。
3. 初始化各类 Driver。
4. 初始化基础 Service。
5. 初始化 UI。
6. 默认进入 Home Page。
7. 后台 Service 持续更新系统状态。

---

## 8. 核心运行逻辑

系统运行后，主要由以下几条逻辑链路组成：

```text
1. UI 显示链路
2. 系统状态链路
3. 传感器数据链路
4. 时间驱动宠物表现链路
5. 音频输入/输出链路
6. AI 对话链路
```

---

## 9. UI 显示逻辑

UI 层不直接读取硬件，而是从 Service 获取状态。

```mermaid
flowchart LR
    WIFI["wifi_service"] --> DATA["app_data_flow"]
    TIME["time_service"] --> DATA
    SENSOR["sensor_service"] --> DATA
    AUDIO["audio_service"] --> DATA
    AI["ai_service"] --> DATA

    DATA --> STATUS["Status Bar"]
    DATA --> HOME["app_home_page"]
    DATA --> INFO["app_info_page"]

    AI --> FLOW["app_ai_flow"]
    FLOW --> FOOTER["AI Footer"]
```

### Home Page 逻辑

`app_home_page` 负责展示桌宠主界面。

主要输入：

- 当前时间
- Wi-Fi 状态
- 传感器状态
- AI 状态
- 宠物状态
- 资源图片

主要输出：

- 宠物图像
- 状态提示
- 基础 UI 元素

首页不直接判断硬件状态，而是通过 Service 获取数据。
实际代码中，Home 页消费 `app_data_flow` 生成的 ViewModel；时间段宠物图、温湿度、网络和 AI 状态都先在 App 层完成投影，再交给 UI 渲染。

---

## 10. 宠物状态逻辑

当前没有独立宠物状态模块。Home 宠物表现由 `app_data_flow` 根据 Service snapshot 投影到 `app_home_model_t`，再由 `app_home_page` 渲染。

### 输入数据

| 输入 | 来源 |
|---|---|
| 当前时间 | `time_service` |
| 温湿度 | `sensor_service` |
| Wi-Fi 状态 | `wifi_service` |
| AI 状态 | `ai_service` |
| AI Footer active 状态 | `app_ai_flow` / `ai_service` |

### 输出数据

| 输出 | 用途 |
|---|---|
| 宠物时段图 | morning / study / lunch / dinner / fun / sleep 等 |
| 图像资源 ID | 首页显示 |
| 动作策略 | 后续动画扩展 |
| 状态文案 | UI 提示 |

### 时间驱动图像切换

首页左侧宠物图像可以根据系统当前时间切换。

```mermaid
flowchart TD
    TIME["time_service 获取当前时间"] --> DATA["app_data_flow 投影"]
    DATA --> PERIOD{"判断时间段"}
    PERIOD -->|Morning| IMG_MORNING["img_home_pet_morning"]
    PERIOD -->|Day| IMG_DAY["img_home_pet_day"]
    PERIOD -->|Evening| IMG_EVENING["img_home_pet_evening"]
    PERIOD -->|Night| IMG_NIGHT["img_home_pet_night"]

    IMG_MORNING --> HOME["app_home_page 显示"]
    IMG_DAY --> HOME
    IMG_EVENING --> HOME
    IMG_NIGHT --> HOME
```

当前建议时间段：

| 时间段 | 宠物状态 |
|---|---|
| 05:30 - 08:30 | morning |
| 08:30 - 11:30 | study_am |
| 11:30 - 13:30 | lunch |
| 13:30 - 17:30 | study_pm |
| 17:30 - 19:30 | dinner |
| 19:30 - 22:00 | fun |
| 其他有效时间 | sleep |
| 时间无效 | study_am |

具体资源命名建议：

```text
img_home_pet_morning
img_home_pet_day
img_home_pet_evening
img_home_pet_night
```

---

## 11. Info Page 状态逻辑

`app_info_page` 负责显示系统真实状态。

### 显示内容

| 显示项 | 数据来源 |
|---|---|
| Wi-Fi 状态 | `wifi_service` |
| IP 地址 | `wifi_service` |
| AI 状态 | `ai_service` 或网络状态推导 |
| Mic 状态 | `audio_service` |
| SD Card 状态 | `sd_service` |
| 系统时间 | `time_service` |

### 状态数据流

```mermaid
flowchart LR
    WIFI_DRV["ESP-IDF Wi-Fi"] --> WIFI_SERVICE["wifi_service"]
    SD_SLOT["Micro SD"] --> SD_SERVICE["sd_service"]
    AUDIO_DRV["Audio input"] --> AUDIO_SERVICE["audio_service"]
    SNTP["SNTP / RTC"] --> TIME_SERVICE["time_service"]

    WIFI_SERVICE --> INFO["app_info_page"]
    SD_SERVICE --> INFO
    AUDIO_SERVICE --> INFO
    TIME_SERVICE --> INFO
    WIFI_SERVICE --> AI_STATE["AI 状态推导"]
    AI_STATE --> INFO
```

### AI 状态建议

AI 状态可以先根据网络状态推导：

| 条件 | AI 状态 |
|---|---|
| Wi-Fi 未连接 | Offline |
| Wi-Fi 已连接但云端不可用 | Unavailable |
| Wi-Fi 已连接且云端可用 | Ready |
| 正在请求 ASR / LLM / TTS | Busy |
| 最近一次请求失败 | Error |

---

## 12. 音频系统设计

音频系统分为两层：

```text
audio_input / audio_output   负责底层输入输出
audio_service                负责统一管理输入/输出链路
```

### 12.1 设计原则

音频模块应尽量保持纯粹：

- 输入模块只负责采集音频。
- 输出模块只负责播放音频。
- `audio_service` 负责启动、停止、读、写、查询状态。
- 聊天、唤醒、ASR、TTS 逻辑不放在底层音频模块中。

### 12.2 音频模块关系

```mermaid
flowchart TD
    SR["sr_service<br/>AudioService input token"] --> AUDIO_SERVICE["audio_service"]
    AI["ai_service<br/>TTS playback owner"] --> AUDIO_SERVICE

    AUDIO_SERVICE --> AUDIO_INPUT["audio_input<br/>start / stop / read / status"]
    AUDIO_SERVICE --> AUDIO_OUTPUT["audio_output<br/>start / stop / write / status"]

    AUDIO_INPUT --> BSP_AUDIO["bsp_audio / I2S Mic"]
    AUDIO_OUTPUT --> BSP_AUDIO_OUT["bsp_audio / I2S Speaker"]
```

### 12.3 audio_service 职责

`audio_service` 建议只负责：

| 能力 | 说明 |
|---|---|
| 启动输入链路 | 打开麦克风采集 |
| 关闭输入链路 | 停止麦克风采集 |
| 读取输入音频 | 从输入 buffer 读取 PCM |
| 查询输入状态 | stopped / running / error |
| 启动输出链路 | 打开扬声器播放 |
| 关闭输出链路 | 停止扬声器播放 |
| 写入输出音频 | 写入 PCM 播放数据 |
| 查询输出状态 | stopped / running / error |

### 12.4 输入输出链路

音频输入链路：

```text
Mic → I2S → audio_input → audio_service → sr_service → AFE mono PCM stream → ai_service
```

音频输出链路：

```text
cloud TTS PCM → ai_service → audio_service → audio_output → I2S → Speaker
```

输入和输出链路应尽量独立，避免把系统设计成固定半双工模式。是否暂停输入、是否允许播放时继续监听，应由上层业务策略决定。
当前主链路中，播放期打断不依赖本地 VAD；设备在 WakeNet 后持续上行 AFE 后 PCM，cloud 负责 endpointing、stop intent 和 `turn_new` 输出边界，AIService 根据新的 turn 边界停止旧播放并丢弃迟到输出。

---

## 13. AI 对话链路

AI 对话链路由多个模块协作完成。

```mermaid
sequenceDiagram
    participant User as 用户
    participant App as AppApplication / app_ai_flow
    participant Audio as audio_service
    participant SR as sr_service
    participant AI as ai_service
    participant WS as ws_client
    participant Cloud as Cloud endpointing / ASR / LLM / TTS
    participant Footer as AI Footer
    participant Speaker as audio_output

    User->>App: BOOT 长按打开 AI Footer
    App->>AI: ai_service_set_enabled(true)
    App->>Footer: THINKING / Connecting
    AI->>SR: sr_service_set_active(true)
    AI->>WS: session_start
    WS->>Cloud: session_start
    Cloud->>WS: session_start_ack(session_id)
    WS->>AI: session active
    AI->>App: AI_SERVICE_EVENT_LISTENING
    App->>Footer: LISTENING / 等待唤醒
    User->>SR: 唤醒词
    SR->>AI: SR_SERVICE_EVENT_WAKE_WORD
    AI->>WS: wake_start(reason="wake_word")
    AI->>SR: sr_service_stream_reset()
    AI->>App: AI_SERVICE_EVENT_LISTENING
    App->>Footer: LISTENING / 开始上行
    Audio->>SR: AudioService input PCM
    SR->>AI: AFE mono PCM stream
    AI->>WS: binary PCM stream
    WS->>Cloud: WebSocket binary PCM
    Cloud->>Cloud: endpointing / stop intent
    Cloud->>WS: turn_new / output_text
    WS->>AI: turn boundary / reply text
    AI->>App: AI_SERVICE_EVENT_THINKING / REPLY_TEXT
    App->>Footer: THINKING / 文本
    Cloud->>WS: binary PCM stream
    WS->>AI: stream PCM
    AI->>Audio: 连续写入 TTS PCM
    AI->>App: AI_SERVICE_EVENT_SPEAKING
    App->>Footer: SPEAKING
    Audio->>Speaker: 播放语音
    Cloud->>WS: turn_done 或 session_close
    WS->>AI: turn 收口
    AI->>Audio: stop output if needed
    AI->>App: AI_SERVICE_EVENT_LISTENING / DONE / ERROR
    App->>Footer: 更新 AI Footer
```

---

## 14. AI Footer 状态机

AI Footer 是全局底栏的 AI 状态投影，不是独立页面。状态应保持简单，建议收敛为：

```text
IDLE
LISTENING
THINKING
SPEAKING
ERROR
```

### 状态说明

| 状态 | 说明 |
|---|---|
| `IDLE` | AI 未激活，或远端/本地主动收口后回到默认 Footer |
| `LISTENING` | AI Session 已 active；WakeNet 前 gate 关闭，WakeNet 后 AFE mono PCM 持续上行 |
| `THINKING` | cloud 已用 `turn_new` 确认新输出上下文，设备等待文本或音频 |
| `SPEAKING` | 正在播放 cloud 返回的 TTS PCM |
| `ERROR` | 网络、音频、AI 请求等异常 |

### 状态转换图

```mermaid
stateDiagram-v2
    [*] --> IDLE

    IDLE --> THINKING: enable AI / session_start
    THINKING --> LISTENING: session_start_ack
    LISTENING --> LISTENING: wake_start / input gate open
    LISTENING --> THINKING: cloud turn_new
    THINKING --> SPEAKING: output_text / binary PCM
    SPEAKING --> LISTENING: turn_done
    THINKING --> THINKING: new turn_new replaces old turn
    SPEAKING --> THINKING: new turn_new / stop old playback

    LISTENING --> IDLE: session_close idle/no_voice/client_request
    THINKING --> IDLE: session_close idle/no_voice/client_request
    SPEAKING --> IDLE: session_close idle/no_voice/client_request
    THINKING --> ERROR: ai request failed / protocol error
    SPEAKING --> ERROR: playback failed
    ERROR --> IDLE: recover / timeout
```

### 设计原则

`app_ai_flow` 只负责 AI 模式开关和 Footer 表现，不直接实现：

- 麦克风驱动
- 扬声器驱动
- WakeNet / AFE 处理
- ASR 协议细节
- LLM 协议细节
- TTS 协议细节

这些能力分别由 `audio_service`、`sr_service`、`ai_service` 和 cloud 提供。App 层只消费 `AI_SERVICE_EVENT_*`，并把状态和文本投影到 Footer。

---

## 15. 系统核心数据流

### 15.1 全局数据流

```mermaid
flowchart TD
    subgraph INPUT["输入数据"]
        MIC["麦克风"]
        SENSOR_HW["温湿度传感器"]
        WIFI_HW["Wi-Fi 网络"]
        TIME_SRC["SNTP / RTC"]
        USER_INPUT["按键 / 触摸"]
    end

    subgraph SERVICE["服务处理"]
        AUDIO_SERVICE["audio_service"]
        SR_SERVICE["sr_service"]
        SENSOR_SERVICE["sensor_service"]
        WIFI_SERVICE["wifi_service"]
        TIME_SERVICE["time_service"]
        AI_SERVICE["ai_service"]
    end

    subgraph APP["应用表现"]
        APP_DATA["app_data_flow"]
        APP_AI["app_ai_flow"]
        PAGE_MANAGER["app_page_manager"]
        HOME["Home Page"]
        GAME["Game Page"]
        INFO["Info Page"]
        FOOTER["AI Footer"]
        SPEAKER["扬声器输出"]
    end

    MIC --> AUDIO_SERVICE
    AUDIO_SERVICE --> SR_SERVICE
    SR_SERVICE --> AI_SERVICE
    AI_SERVICE --> AUDIO_SERVICE
    AUDIO_SERVICE --> SPEAKER

    SENSOR_HW --> SENSOR_SERVICE
    WIFI_HW --> WIFI_SERVICE
    TIME_SRC --> TIME_SERVICE
    USER_INPUT --> PAGE_MANAGER
    USER_INPUT --> APP_AI

    SENSOR_SERVICE --> APP_DATA
    WIFI_SERVICE --> APP_DATA
    TIME_SERVICE --> APP_DATA
    AUDIO_SERVICE --> APP_DATA
    AI_SERVICE --> APP_DATA
    AI_SERVICE --> APP_AI

    PAGE_MANAGER --> HOME
    PAGE_MANAGER --> GAME
    PAGE_MANAGER --> INFO
    APP_DATA --> HOME
    APP_DATA --> INFO
    APP_AI --> FOOTER
```

---

## 16. 事件与状态同步

项目可以采用轻量事件机制，也可以由 APP 定时查询 Service 状态。

推荐方式：

```text
低频状态：APP 定时查询
高频数据：Service 回调或消息队列
音频数据：Ring Buffer / Stream Buffer
UI 更新：统一回到 UI 线程执行
```

### 状态类型建议

| 类型 | 示例 | 推荐方式 |
|---|---|---|
| 低频状态 | Wi-Fi、IP、AI Ready | 查询 / 事件 |
| 传感器数据 | 温度、湿度 | 定时查询 |
| UI 状态 | 页面切换、AI Footer 状态 | APP 内部状态机 |
| 音频 PCM | Mic PCM、TTS PCM | Buffer / Queue |
| 错误状态 | 网络错误、播放失败 | 事件 |

---

## 17. 任务模型

项目运行时可以包含以下任务：

| 任务 | 职责 |
|---|---|
| Main Task | 系统初始化 |
| UI Task | LVGL 刷新、页面事件处理 |
| Wi-Fi Task | 网络连接和状态更新 |
| Sensor Task | 周期性读取温湿度 |
| Audio Input Task | 麦克风采集 |
| Audio Output Task | 扬声器播放 |
| SR Feed Task | 从 AudioService 读取输入并 feed ESP-SR AFE |
| SR Detect Task | fetch AFE 输出、产生 WakeNet 事件、写 stream ringbuf |
| AI TX Worker | 管理 session、发送协议消息和 binary PCM |
| AI RX Worker | 接收 cloud 下行事件、文本、TTS PCM 和收口事件 |

### 任务关系图

```mermaid
flowchart TD
    MAIN["Main Task"] --> UI["UI Task"]
    MAIN --> WIFI["Wi-Fi Service Task"]
    MAIN --> SENSOR["Sensor Service Task"]
    MAIN --> AUDIO_IN["Audio Input Task"]
    MAIN --> AUDIO_OUT["Audio Output Task"]
    MAIN --> SR_FEED["SR Feed Task"]
    MAIN --> SR_DETECT["SR Detect Task"]
    MAIN --> AI_TX["AI TX Worker"]
    MAIN --> AI_RX["AI RX Worker"]

    AUDIO_IN --> SR_FEED
    SR_FEED --> SR_DETECT
    SR_DETECT --> AI_TX
    AI_TX --> AI_RX
    AI_RX --> AUDIO_OUT

    WIFI --> UI
    SENSOR --> UI
    AI_TX --> UI
    AI_RX --> UI
```

### 设计原则

- UI 更新必须集中在 UI 线程或受控上下文中。
- 音频采集和播放不要阻塞 UI。
- 网络请求不要阻塞 UI。
- 传感器读取失败不能影响主页显示。
- AI 服务失败不能导致系统整体崩溃。

---

## 18. 资源管理设计

项目资源包括：

- 宠物图片
- 图标
- 字体
- 音频提示音
- UI 配置
- 默认配置

### 资源命名建议

```text
img_home_pet_morning
img_home_pet_day
img_home_pet_evening
img_home_pet_night

img_home_pet_idle
img_home_pet_listening
img_home_pet_speaking
img_home_pet_error

icon_wifi_on
icon_wifi_off
icon_sensor
icon_ai_ready
icon_ai_error
```

### 设计原则

- APP 层通过资源 ID 使用资源。
- 不在业务代码中硬编码底层图片数组名。
- 后续可以增加 `resource_manager` 统一管理资源映射。

---

## 19. 错误处理策略

系统应优先保证基础 UI 可用。

| 错误 | 处理策略 |
|---|---|
| Wi-Fi 断开 | Info Page 显示 Offline，AI 状态显示 Offline |
| 传感器读取失败 | 显示 N/A，不影响首页 |
| 时间未同步 | 使用默认时间段或 RTC 时间 |
| ASR / endpointing 失败 | AIService 收口当前 session，AI Footer 显示 ERROR 后恢复 |
| LLM 失败 | AI Footer 显示错误状态，不影响其他页面 |
| TTS 失败 | 停止播放，AI Footer 回到可恢复状态 |
| 音频输入失败 | SRService 上报 fatal ERROR，AIService 收口 AI 会话 |
| 音频输出失败 | 禁用播放，系统继续运行 |

---

## 20. 后续开发建议

### 20.1 优先保证架构边界

后续开发时，优先保证：

```text
APP 不直接碰硬件
Service 不直接碰 UI
Driver 不包含业务状态
BSP 不包含业务逻辑
```

### 20.2 模块开发顺序建议

建议按以下顺序推进：

```text
1. BSP / Driver 基础稳定
2. Service 能力稳定
3. Application 页面接入
4. 状态机和数据流完善
5. AI / Audio 复杂链路增强
```

### 20.3 Day 8 音频相关建议

音频相关开发建议拆为：

```text
audio_input
audio_output
audio_service
sr_service
ai_service
app_ai_flow / AI Footer
```

其中：

- `audio_input` / `audio_output` 只处理输入输出。
- `audio_service` 只管理音频链路。
- `sr_service` 只处理 WakeNet 事件和 AFE mono PCM stream。
- `ai_service` 处理 session/gate/turn/ws/playback/watchdog。
- `app_ai_flow` 只处理 AI active 开关和 AI Footer 投影。
- cloud 负责 endpointing、stop intent、`turn_new` 边界和 session 收口。

---

## 21. 总结

本项目采用：

```text
Application → Service → HAL / Driver → BSP → ESP-IDF
```

的分层架构。

核心思想是：

- BSP 解决板级差异。
- Driver 解决外设访问。
- Service 提供稳定基础能力。
- Application 组合 Service 完成产品体验。

项目底层通过 BSP 和 Driver 接入硬件，通过 Service 将硬件能力转化为系统能力，再由 Application 层完成 Home / Game / Info 页面、AI Footer 和按键产品语义等业务逻辑。

当前 AI 主链路是：

```text
AppApplication / app_ai_flow
  -> AIService session / input gate / turn / playback
  -> SRService WakeNet + AFE mono PCM stream
  -> AudioService input/output
  -> Cloud endpointing / ASR / LLM / TTS / stop intent / session close
```

该设计的目标不是一次性定义所有接口，而是为后续模块化开发提供清晰边界，避免模块职责混乱，使项目可以逐步扩展和维护。
