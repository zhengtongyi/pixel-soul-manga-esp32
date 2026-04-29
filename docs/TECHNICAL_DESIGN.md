# Pixel Soul Manga 技术架构设计 v0.5-interaction

## 1. 架构目标

本版本围绕新的交互模型重新定义设备端架构：

- 三主页面：Home / Game / Info。
- AI 不再是独立 Chat 页面，而是全局底部 AI Footer / ChatOverlay。
- AI 可由 BOOT 长按或唤醒词“你好，小智”触发。
- BOOT 单击用于页面循环，双击用于返回 Home。
- KEY 只作为当前页面操作键。
- P0 使用 MockAIClient，P3 接入自研 Pixel Soul Cloud。

## 2. 总体架构

```text
Application Layer
  PageManager
  ChatOverlayController
  GameController
  InfoController
  PetStateMachine

Service Layer
  EventBus
  ButtonService
  UIService
  FooterBarManager
  AIService
  AudioService
  WakeWordService
  SensorService
  RTCService
  StorageService
  NetworkService

Driver / Component Layer
  espressif/button
  LVGL
  RLCD Driver
  esp_timer
  nvs_flash
  FATFS / SD
  Wi-Fi / esp_event
  esp_codec_dev candidate

Platform
  ESP-IDF + FreeRTOS
```

## 3. 页面架构调整

### 3.1 页面枚举

```c
typedef enum {
    PAGE_HOME = 0,
    PAGE_GAME,
    PAGE_INFO,
} page_id_t;
```

`PAGE_CHAT` 不进入 MVP。Chat 由 `ChatOverlayController` 以 Footer Overlay 形式呈现。

### 3.2 页面循环

```text
Home --BOOT_SINGLE--> Game
Game --BOOT_SINGLE--> Info
Info --BOOT_SINGLE--> Home
```

### 3.3 全局 Home

```text
任意页面 / 任意状态 --BOOT_DOUBLE--> Home
```

如果 AI Footer 正在工作，BOOT 双击应先停止 AI 会话、停止音频、收起 Footer，再回 Home。

## 4. 按键架构

### 4.1 技术选型

按键底层采用 `espressif/button` 组件。

`ButtonService` 负责：

- 注册 KEY 和 BOOT_KEY。
- 接收 Button 组件事件。
- 转换为项目 AppEvent。
- 投递到 EventBus。

### 4.2 BOOT 事件映射

ButtonService 只上报原始按键事件，BOOT 按键的业务映射由 AppCore Dispatcher 完成：

| Button 事件 | 原始事件 | AppCore 映射 | 行为 |
|---|---|---|---|
| Single Click | `APP_EVENT_BUTTON { BOOT, SINGLE_CLICK }` | `APP_EVENT_NAV_NEXT_PAGE` | 下一页 |
| Double Click | `APP_EVENT_BUTTON { BOOT, DOUBLE_CLICK }` | `APP_EVENT_NAV_HOME` | 返回 Home |
| Long Press Start | `APP_EVENT_BUTTON { BOOT, LONG_PRESS }` | `APP_EVENT_AI_ACTIVATE` | 打开 AI Footer |

### 4.3 KEY 事件映射

ButtonService 只上报原始按键事件，KEY 动作由 PageManager 根据当前页面处理：

| Button 事件 | 原始事件 | 消费方 | 行为 |
|---|---|---|---|
| Single Click | `APP_EVENT_BUTTON { KEY, SINGLE_CLICK }` | PageManager | Game 页：增加功德 |
| Long Press Start | `APP_EVENT_BUTTON { KEY, LONG_PRESS }` | PageManager | Game 页：增加功德 |
| Long Press Hold | `APP_EVENT_BUTTON { KEY, LONG_HOLD }` | PageManager | Game 页：增加功德 |

## 5. EventBus 事件模型

```c
typedef enum {
    APP_EVENT_NONE = 0,

    // Raw input events
    APP_EVENT_BUTTON,

    // Business events
    APP_EVENT_NAV_NEXT_PAGE,
    APP_EVENT_NAV_HOME,
    APP_EVENT_AI_ACTIVATE,

    APP_EVENT_PAGE_CHANGED,

    APP_EVENT_AI_LISTENING,
    APP_EVENT_AI_UPLOADING,
    APP_EVENT_AI_THINKING,
    APP_EVENT_AI_SPEAKING,
    APP_EVENT_AI_REPLY_TEXT,
    APP_EVENT_AI_DONE,
    APP_EVENT_AI_ERROR,

    APP_EVENT_AUDIO_PLAY_DONE,
    APP_EVENT_SENSOR_UPDATED,
    APP_EVENT_NETWORK_CONNECTED,
    APP_EVENT_NETWORK_DISCONNECTED,
} app_event_type_t;
```

### 事件流

```text
ButtonService
  -> APP_EVENT_BUTTON { id, action }

AppCore Dispatcher
  -> BOOT single click -> APP_EVENT_NAV_NEXT_PAGE -> PageManager
  -> BOOT double click -> APP_EVENT_NAV_HOME -> PageManager
  -> BOOT long press   -> APP_EVENT_AI_ACTIVATE -> ChatOverlayController
  -> KEY actions       -> PageManager handle_key_button()

PageManager
  -> next_page()
  -> go_home()
  -> handle_key_button()

ChatOverlayController
  -> activate()
  -> close()
  -> set_reply_text()
  -> done()
  -> error()
```

## 6. AI 激活统一入口

BOOT 长按和唤醒词都应进入统一事件：

```text
APP_EVENT_BUTTON { BOOT, LONG_PRESS }
APP_EVENT_WAKE_WORD_DETECTED (future P2)
        ↓
APP_EVENT_AI_ACTIVATE (mapped by AppCore)
        ↓
ChatOverlayController.activate()
```

ChatOverlayController 不关心用户是通过按键还是语音唤醒。

P2 Future: WakeWordService may emit APP_EVENT_WAKE_WORD_DETECTED.
AppCore should map it to APP_EVENT_AI_ACTIVATE.

## 7. ChatOverlayController

### 7.1 职责

- 打开 / 关闭 AI Footer。
- 管理 AI 会话状态。
- 将 AI 状态映射到 FooterBar 显示。
- 调用 AIService 启动 / 停止会话。
- 协调 AudioService 开始/停止录音和播放。
- 接收云端返回文本并触发 Footer 滚动/轮播。

### 7.2 状态机

```text
CLOSED
  ↓ AI_ACTIVATE
LISTENING
  ↓ user speech end
UPLOADING
  ↓ upload done
THINKING
  ↓ ai text / audio ready
SPEAKING
  ↓ audio done
RESULT
  ↓ timeout / BOOT_SINGLE
CLOSED

任意状态 -> ERROR
```

### 7.3 AI Footer 激活时按键行为

| 状态 | BOOT 单击 | BOOT 双击 | BOOT 长按 |
|---|---|---|---|
| Listening | 取消并收起 | 停止并 Home | 重新监听 |
| Uploading | 取消并收起 | 停止并 Home | 重新监听 |
| Thinking | 取消并收起 | 停止并 Home | 重新监听 |
| Speaking | 停止播放并收起 | 停止并 Home | 重新监听 |
| Result | 收起 | Home | 重新监听 |
| Error | 收起 | Home | 重新监听 |

## 8. FooterBarManager

FooterBar 从普通提示栏升级为核心交互组件。

### 8.1 Footer 模式

```c
typedef enum {
    FOOTER_MODE_DEFAULT,
    FOOTER_MODE_AI_LISTENING,
    FOOTER_MODE_AI_UPLOADING,
    FOOTER_MODE_AI_THINKING,
    FOOTER_MODE_AI_SPEAKING,
    FOOTER_MODE_AI_TEXT_SCROLL,
    FOOTER_MODE_AI_ERROR,
} footer_mode_t;
```

### 8.2 默认模式

根据页面显示操作提示：

- Home：`BOOT下一页  双击HOME  长按AI`
- Game：`KEY得分  长按连击  BOOT下一页`
- Info：`BOOT下一页  双击HOME  长按AI`

### 8.3 AI 模式

| 模式 | 文本 |
|---|---|
| LISTENING | `LISTENING...` |
| UPLOADING | `UPLOADING...` |
| THINKING | `THINKING...` |
| SPEAKING | `SPEAKING...` 或 AI 文本 |
| TEXT_SCROLL | `AI: <display_text>` |
| ERROR | `AI ERROR` / `NET ERROR` |

## 9. WakeWordService

### 9.1 职责

- 在空闲状态监听唤醒词。
- 默认唤醒词：“你好，小智”。
- 检测成功后投递 `APP_EVENT_WAKE_WORD_DETECTED`。
- 在 AI 会话期间暂停监听，避免与录音会话争抢 Mic。
- 会话结束后恢复监听。

### 9.2 阶段实现

| 阶段 | 实现 |
|---|---|
| P0 | 不实现真实唤醒词，只保留接口 |
| P1 | 串口/测试事件模拟唤醒词 |
| P2 | 接入本地唤醒词检测 |
| P3 | 唤醒词 + 云端音频流会话闭环 |

## 10. AudioService 资源仲裁

音频输入必须统一仲裁：

```text
Idle: WakeWordService 使用 Mic 监听
AI Session: WakeWordService 暂停，ChatOverlay/AudioService 使用 Mic 录音
Session End: 恢复 WakeWordService
```

所有音频输出也必须通过 AudioService：

- Game 音效。
- 系统提示音。
- AI TTS。

## 11. AIService 与 AIClient

### 11.1 AIClient 类型

```text
AIService
  ├── MockAIClient        P0
  └── CustomCloudAIClient P3
```

### 11.2 MockAIClient

P0 使用 MockAIClient 模拟：

```text
LISTENING -> THINKING -> SPEAKING -> RESULT
```

返回固定文本，如：

```json
{
  "display_text": "记得带伞",
  "speak_text": "今天可能会下雨，出门记得带伞哦。"
}
```

### 11.3 CustomCloudAIClient

P3 对接 Pixel Soul Cloud：

- WebSocket 连接。
- 音频上传。
- 状态接收。
- display_text / speak_text 接收。
- TTS 音频接收或下载。

## 12. 阶段路线

| 阶段 | 目标 |
|---|---|
| P0 | 三页面 + Button + AI Footer Mock |
| P1 | 真实 RTC/SHTC3/Info，Footer 分段轮播 |
| P2 | AudioService、WakeWordService、Footer 滚动 |
| P3 | CustomCloudAIClient + Pixel Soul Cloud |

## 13. 线程安全规则

1. Button 回调只投递事件。
2. WakeWord 回调只投递事件。
3. esp_timer 回调只投递事件。
4. LVGL API 只在 UI Task 调用。
5. Audio 回调不直接改 UI。
6. 网络回调不直接改 UI。
7. Controller 不直接访问 Driver。
8. Page 不直接访问 Service 之外的底层对象。

