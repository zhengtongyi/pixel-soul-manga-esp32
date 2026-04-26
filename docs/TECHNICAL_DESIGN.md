# Pixel Soul Manga 技术架构设计

| 字段 | 内容 |
|---|---|
| 文档版本 | v0.4-cn |
| 状态 | 中文架构基线 |
| 产品版本 | MVP v0.1+ |
| 硬件 | ESP32-S3-RLCD-4.2 类设备 |
| 屏幕 | 400×300 横屏，1bit 黑白 |
| AI 后端 | 自研 Pixel Soul Cloud |

## 1. 架构目标

固件架构必须满足已冻结的 MVP PRD，同时保持嵌入式求职项目的可实现性、可解释性和可扩展性。

核心目标：

1. 支持 Home、Chat、Game、Info 四个 MVP 页面。
2. 保证 UI 可在 400×300 1bit 屏幕上实现。
3. 采用成熟 ESP-IDF / Espressif 组件解决底层通用能力。
4. 自研产品逻辑：页面流、角色状态、交互、AI 状态映射。
5. P0 可在无云端 AI 情况下通过 MockAIClient 跑通。
6. P3 可替换为 CustomCloudAIClient，对接自研 Pixel Soul Cloud。
7. 保持 Driver、Service、Controller、Page 解耦。

## 2. 技术路线

```text
ESP-IDF + FreeRTOS
  -> 成熟平台组件
  -> 项目服务层
  -> 应用控制器 / 状态机
  -> LVGL 1bit UI 页面
```

### 2.1 成熟组件选型

| 能力 | 组件 / API | 阶段 | 决策 |
|---|---|---|---|
| 按键事件 | `espressif/button` | P0 | 采用 |
| UI 框架 | LVGL v9 | P0 | 采用 |
| 显示驱动 | 官方 RLCD Demo 驱动，封装为 `DisplayService` | P0 | MVP 采用 |
| 定时器 | `esp_timer` | P0 | 采用 |
| 小配置存储 | NVS | P1 | 采用 |
| 文件存储 | FATFS / SD | P1/P2 | 采用 |
| Wi-Fi 状态 | ESP-IDF Wi-Fi + `esp_event` | P1/P2 | 采用 |
| 配网 | SoftAP/Web 或 `wifi_provisioning` | P2 | 计划 |
| 音频 Codec | `esp_codec_dev` 候选 | P2 | 先评估 |
| OTA | `esp_https_ota` | V1.x | 暂缓 |

### 2.2 自研项目模块

以下模块属于项目核心，不应直接替换为示例代码：

- EventBus
- ButtonService
- DisplayService
- UIService
- PageManager
- PetStateMachine
- ChatController
- GameController
- InfoController
- AIService 与 AIClient 抽象
- 1bit UI 组件库

## 3. 系统分层

```text
Application Layer
  PageManager / ChatController / GameController / InfoController / PetStateMachine

Service Layer
  EventBus / ButtonService / DisplayService / UIService / SensorService / RTCService
  AudioService / NetworkService / StorageService / AIService

Driver Layer
  RLCD / KEY / BOOT / SHTC3 / PCF85063 / ES8311 / ES7210 / SD / Wi-Fi

Platform Layer
  ESP-IDF / FreeRTOS / LVGL / ESP Components
```

### 分层职责

- **Platform Layer**：系统基础能力，包括 FreeRTOS、ESP-IDF 初始化、NVS、Wi-Fi 栈、esp_timer、esp_event。
- **Driver Layer**：具体硬件访问，不关心页面和产品逻辑。
- **Service Layer**：将硬件能力封装成可复用服务，并向上投递事件。
- **Application Layer**：产品逻辑、页面切换、AI 状态、游戏逻辑和角色状态机。
- **UI Layer**：页面和组件，只负责展示，不直接访问硬件。

## 4. 事件驱动架构

所有输入源都必须转换为 AppEvent，并进入 EventBus：

- 按键输入
- 传感器更新
- RTC tick
- Wi-Fi 状态变化
- AI 状态变化
- 音频状态变化
- 游戏操作
- 页面超时

```text
Hardware / External Event
        ↓
Service Layer
        ↓
AppEvent
        ↓
EventBus
        ↓
Controller / PageManager / PetStateMachine
        ↓
UI Update
```

建议事件类型：

```c
typedef enum {
    APP_EVENT_NONE = 0,
    APP_EVENT_KEY_SHORT,
    APP_EVENT_KEY_LONG,
    APP_EVENT_BOOT_BACK,
    APP_EVENT_BOOT_CHAT,
    APP_EVENT_BOOT_HOME,
    APP_EVENT_PAGE_CHANGED,
    APP_EVENT_RTC_TICK,
    APP_EVENT_SENSOR_UPDATED,
    APP_EVENT_WIFI_CONNECTED,
    APP_EVENT_WIFI_DISCONNECTED,
    APP_EVENT_IP_ACQUIRED,
    APP_EVENT_SD_MOUNTED,
    APP_EVENT_SD_ERROR,
    APP_EVENT_AUDIO_PLAY_START,
    APP_EVENT_AUDIO_PLAY_DONE,
    APP_EVENT_AUDIO_RECORD_LEVEL,
    APP_EVENT_AI_ONLINE,
    APP_EVENT_AI_OFFLINE,
    APP_EVENT_AI_LISTENING,
    APP_EVENT_AI_THINKING,
    APP_EVENT_AI_SPEAKING,
    APP_EVENT_AI_USER_TEXT,
    APP_EVENT_AI_REPLY_TEXT,
    APP_EVENT_AI_ERROR,
    APP_EVENT_GAME_HIT,
    APP_EVENT_GAME_RESET,
    APP_EVENT_PET_STATE_CHANGED,
} app_event_type_t;
```

## 5. 页面架构

页面枚举：

```c
typedef enum {
    PAGE_HOME = 0,
    PAGE_CHAT,
    PAGE_GAME,
    PAGE_INFO,
} page_id_t;
```

页面接口：

```c
typedef struct {
    page_id_t id;
    void (*on_enter)(void *param);
    void (*on_exit)(void);
    void (*on_event)(const app_event_t *event);
    void (*render)(void);
} page_t;
```

页面流转：

```text
Home --KEY_SHORT--> Game
Game --KEY_SHORT--> Info
Info --KEY_SHORT--> Home

任意页面：
BOOT_LONG   -> Chat
BOOT_DOUBLE -> Home

Chat：
BOOT_SHORT  -> 返回 previous_page
BOOT_DOUBLE -> Home
BOOT_LONG   -> 重新监听
```

## 6. 按键架构

底层采用 `espressif/button`，项目层封装 `ButtonService`。

| Button 组件事件 | 项目事件 | 产品行为 |
|---|---|---|
| BOOT Single Click | `APP_EVENT_BOOT_BACK` | 返回上一级 |
| BOOT Long Press Start | `APP_EVENT_BOOT_CHAT` | 进入 Chat |
| BOOT Double Click | `APP_EVENT_BOOT_HOME` | 返回 Home |
| KEY Single Click | `APP_EVENT_KEY_SHORT` | 当前页面主操作 |
| KEY Long Press Start | `APP_EVENT_KEY_LONG` | 当前页面增强操作 |

规则：Button 回调中禁止直接操作 LVGL、页面或音频，只能投递 AppEvent。

## 7. UI 架构

采用 LVGL + 官方 RLCD flush 封装 + 1bit 原生视觉规范。P0 不强制迁移到 `esp_lvgl_port`，先沿用官方 Demo 能跑通的初始化和刷新逻辑。

UI 组件库建议：

- ui_status_bar
- ui_footer_bar
- ui_card
- ui_speech_bubble
- ui_info_row
- ui_mascot_sprite
- ui_icon
- ui_page_title

三段式布局：

```text
Top Status Bar
Main Content Area
Bottom Footer Hint Bar
```

约束：只使用黑白；不依赖灰阶、透明、阴影、渐变；中文最小 16px；边框 2-3px；每页最多一个主要插画元素。

## 8. 角色状态机

角色状态：

```c
typedef enum {
    PET_STATE_IDLE,
    PET_STATE_HAPPY,
    PET_STATE_HOT,
    PET_STATE_DRY,
    PET_STATE_SLEEP,
    PET_STATE_LISTENING,
    PET_STATE_THINKING,
    PET_STATE_SPEAKING,
    PET_STATE_SURPRISED,
    PET_STATE_ERROR,
} pet_state_t;
```

优先级：AI Speaking / Listening / Thinking > Error > Game Happy > Hot/Dry > Sleep > Idle。

## 9. Chat / AI 架构

真实 AI 后端为自研 Pixel Soul Cloud。固件端通过 AIClient 抽象保证 Mock 与真实云端兼容。

```text
AIService
  ├── MockAIClient       # P0
  └── CustomCloudAIClient # P3，对接 Pixel Soul Cloud
```

ChatController 状态机：

```text
IDLE -> LISTENING -> THINKING -> SPEAKING -> IDLE
任意状态 -> ERROR
```

P0 MockAIClient 必须通过同样的 `APP_EVENT_AI_*` 事件驱动 ChatPage。

## 10. 音频架构

`AudioService` 是唯一允许操作音频输入输出的项目服务。

职责：

1. 初始化 ES8311 / ES7210。
2. 播放本地 WAV 音效。
3. 播放 AI TTS 音频。
4. 采集麦克风音频。
5. 输出 RMS 音量事件。
6. 管理音频资源互斥。

任何 Controller 不允许直接操作 codec。

## 11. 网络与配网

`NetworkService` 负责 Wi-Fi 初始化、连接、事件监听、IP 状态、AI 网络可用性判断和 Info 状态输出。

分阶段：

| 阶段 | 配网方式 |
|---|---|
| P0 | 不接 Wi-Fi / 写死配置 |
| P1 | NVS 保存 Wi-Fi |
| P2 | SoftAP Web 配网 |
| P3 | 真实云端 AI 依赖网络状态 |

## 12. 存储与资源

| 类型 | 存储位置 |
|---|---|
| Wi-Fi、音量、角色选择 | NVS |
| sprite、WAV、persona.json | SD / FATFS |
| 默认资源 | 固件内置 |

MVP 不使用整屏图片作为 UI 主体。

## 13. FreeRTOS 任务模型

目标任务模型：

| Task | 职责 | 阶段 |
|---|---|---|
| LVGL Task | UI tick、页面渲染、UI 更新 | P0 |
| Event Task | 消费 EventBus，分发给 Controller | P0 |
| Sensor Task | 周期读取温湿度、RTC | P1 |
| Audio Task | 播放/录音队列处理 | P2 |
| Network Task | Wi-Fi / 云端网络状态 | P1/P3 |
| AI Task | 真实 AI 会话处理 | P3 |

线程安全规则：只有 LVGL Task 可以直接调用 LVGL API；Button、timer、Wi-Fi、Audio 回调均只允许投递事件。

## 14. 分阶段实施路线

### P0：产品壳闭环

DisplayService、ButtonService、EventBus、PageManager、四页 UI、MockAIClient。

### P1：本地外设数据闭环

SHTC3、RTC、Wi-Fi 状态、NVS、Info 真实状态。

### P2：音频与资源闭环

SD/FATFS、WAV、ES8311、ES7210、Game 音效、Mic RMS。

### P3：真实云端 AI 接入

CustomCloudAIClient、WebSocket、Pixel Soul Cloud、ASR/LLM/TTS、错误恢复。

## 15. 架构结论

本架构用成熟 ESP 组件解决底层能力，用事件驱动和分层架构保证系统可扩展，用 MockAIClient 保证 P0 可落地，用 CustomCloudAIClient 保证未来自研云端 AI 接入兼容。
