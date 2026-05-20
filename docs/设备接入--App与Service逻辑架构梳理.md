# 设备接入--App与Service逻辑架构梳理

## 1. 目标

本文用于梳理 `components/app_application` 和 `components/service` 的逻辑架构，明确各层如何管理逻辑、采用什么业务模型和架构，才能让整体实现更简单、更清晰、更方便后续模块化开发。

推荐总原则：

```text
BSP 层：只管 ESP32 自身外设资源、板级引脚、总线和资源句柄。
Service 层：只管外接芯片能力、资源租约和 snapshot。
AppCore 层：只管业务编排和产品状态机。
UI 层：只管展示，不做业务决策。
```

不要让每个模块都“顺手做一点业务”。项目复杂度主要来自职责边界不清和多套路径并存，因此后续应围绕单向依赖、单 owner、单主链路进行收敛。

BSP 也应避免变成“板级万能层”。BSP 不做具体设备能力，只做 Board Resource Provider；外接芯片的初始化和能力封装交给更密切关联的 Service。

## 2. 当前 components 逻辑架构

当前启动链路大体为：

```text
main/app_main.c
  |
  v
app_application_start()
  |
  v
app_core_start()
  |
  +-- init AppEventBus
  +-- init Display / UI / PageManager
  +-- init Service modules
  +-- register service callbacks
  +-- load initial snapshots
  +-- show Home
  +-- start async/periodic services
  +-- while receive AppEvent
        |
        v
      dispatch_event()
        |
        +-- Button event
        +-- Sensor updated
        +-- Time updated
        +-- Network updated
        +-- SR event
        +-- AI event
        +-- Page navigation
        +-- UI refresh
```

整体流向可抽象为：

```text
+------------------+
| Service modules  |
|------------------|
| button           |
| network          |
| sensor           |
| time             |
| audio            |
| sr               |
| ai               |
+--------+---------+
         |
         | callbacks / snapshots
         v
+------------------+
| AppEventBus      |
+--------+---------+
         |
         v
+------------------+
| AppCore          |
|------------------|
| init             |
| event dispatch   |
| business policy  |
| state transition |
+--------+---------+
         |
         v
+------------------+
| UI / PageManager |
|------------------|
| Home             |
| Game             |
| Info             |
| Footer/Chat      |
+------------------+
```

这个方向是正确的：Service 不直接碰 UI，UI 不直接碰硬件，AppCore 做中间编排。

后续需要进一步明确：

```text
哪些逻辑归 AppCore？
哪些逻辑归 Service？
哪些逻辑归 UI？
```

## 3. 推荐采用的业务模型

建议项目统一采用以下模型：

```text
BSP     = Board resource provider
Service = Driver-like capability owner
AppCore = Product state machine / orchestrator
UI      = Projection / View
```

类比 Linux 系统：

```text
SoC pinmux / bus resource -> BSP
external device driver    -> Service
driver/subsystem          -> Service
init/systemd/app          -> AppCore
userspace display         -> UI
/proc / sysfs             -> snapshot
uevent/netlink            -> AppEvent
```

BSP 只回答“这块板有什么 ESP32 资源、这些资源如何初始化和共享”；Service 回答“基于这些资源，对外提供什么设备能力”。

## 4. BSP 层：板级资源模型

BSP 应收敛为 Board Resource Provider，只管理 ESP32-S3 自身外设资源、板级引脚、总线初始化和资源句柄。

BSP 层只回答：

```text
这块板有哪些引脚？
I2C / I2S / SPI / LCD bus 如何初始化？
同一条物理总线如何只初始化一次并共享？
外接芯片的 I2C 地址、GPIO、供电/使能脚是什么？
```

BSP 不回答：

```text
ES7210/ES8311 如何提供录音和播放能力。
SHTC3 如何转换温湿度业务数据。
PCF85063 如何同步系统时间。
LCD 页面显示什么。
Button 在当前 App 状态下代表什么业务动作。
```

推荐 BSP 保留：

```text
board pin map
board config
i2c bus resource
i2s bus resource
spi/lcd bus resource
gpio resource
必要的板级电源/enable pin 基础控制
```

推荐 BSP 不再长期负责：

```text
audio codec 业务能力
sensor 业务能力
RTC/time 业务能力
display UI 业务能力
button 产品语义
```

外接芯片交给更密切关联的 Service：

```text
ES7210 / ES8311 -> AudioService / audio_codec backend
SHTC3           -> SensorService
PCF85063        -> TimeService
LCD panel       -> DisplayService
BOOT / KEY GPIO -> ButtonService
SD card         -> StorageService / SDService
Wi-Fi           -> NetworkService
```

BSP 和 Service 的边界：

```text
BSP:
  提供 I2C bus handle、I2S tx/rx handle、GPIO、外设地址、板级配置。

Service:
  基于 BSP 资源初始化外接芯片，提供可被 AppCore 使用的能力和 snapshot。
```

最重要的约束：一条物理总线只能由 BSP 初始化一次，Service 只能获取和使用 BSP 提供的 bus handle，不能各自重复初始化总线。

## 5. Service 层：能力模型

Service 层只回答：

```text
我能提供什么能力？
我当前资源状态是什么？
我发生了什么事件？
```

Service 不回答：

```text
这个事件对产品意味着什么？
应该切哪个页面？
Footer 应该显示什么文案？
用户下一步应该做什么？
```

### 5.1 AudioService

AudioService 只负责音频硬件资源门面：

```text
input token lease
output token lease
start/read/stop input
start/write/stop output
volume
snapshot
```

AudioService 不负责：

```text
这段 PCM 是用户问题还是测试录音。
播放完成后 AI 应该回 LISTENING 还是 IDLE。
```

### 5.2 SRService

SRService 只负责语音感知和 turn PCM：

```text
WakeNet
VAD
pre-roll
turn PCM buffer
speech_start
speech_end
timeout
interrupt detect
snapshot
```

SRService 不负责：

```text
是否调用 ai_service_activate()。
是否调用 ai_service_submit_pcm_turn()。
Footer 显示什么。
```

### 5.3 AIService

AIService 只负责 AI 会话和 Cloud 交互：

```text
session_id
turn_id
Cloud ws
send audio turn
recv reply
playback
cancel
end
reconnect
snapshot
```

AIService 不负责：

```text
KEY 怎么解释。
WakeNet 怎么解释。
VAD 怎么解释。
页面怎么切。
```

### 5.4 Network / Time / Sensor

```text
NetworkService:
  Wi-Fi / provisioning / status snapshot

TimeService:
  RTC / SNTP / time snapshot

SensorService:
  sensor snapshot
```

跨服务联动，例如“网络连上后触发时间同步”，可以由 AppCore 编排，或者后续拆成 `AppSystemPolicy`，不要让 NetworkService 直接操作 TimeService。

## 6. AppCore 层：产品状态机模型

AppCore 是唯一回答这些问题的地方：

```text
按钮动作在当前产品状态下是什么意思？
WakeNet 事件在当前状态下是什么意思？
VAD speech_end 后要不要提交 AI？
AI error 后要不要退出会话？
网络连上后要不要同步时间？
当前页面是否需要刷新？
```

也就是说，AppCore 管“业务语义”。

建议 AppCore 内部按逻辑拆成几个 flow/policy：

```text
AppCore
  |
  +-- app_input_policy
  |     - BOOT / KEY 解释
  |
  +-- app_ai_flow
  |     - SR event -> AIService
  |     - AI event -> SRService / UI
  |
  +-- app_data_flow
  |     - sensor / time / network snapshot 更新
  |
  +-- app_nav_flow
        - 页面导航
```

注意：不一定一开始就要拆很多文件，但逻辑上应按这个模型组织。

## 7. UI 层：投影模型

UI 不应该知道业务怎么发生，只应该显示 AppCore 给它的状态。

UI 层只回答：

```text
现在 Home 页面怎么画？
现在 Info 页面怎么画？
现在 Footer 显示什么？
现在 status bar 显示什么？
```

UI 不应该回答：

```text
AI active 时 KEY 单击是不是 cancel？
AI speaking 时 VAD speech 是不是 interrupt？
Network connected 后是否 sync time？
```

推荐 UI 接口逐渐变成 view-model 风格：

```c
app_ui_set_home_model(&model);
app_ui_set_info_model(&model);
app_ui_set_footer_model(&model);
```

而不是 UI 页面内部到处拉 `sensor_snapshot / network_snapshot / ai_snapshot / sr_snapshot` 后自己推导业务。

## 8. 推荐整体架构图

```text
                 ESP32-S3 Hardware / Board
                              |
                              v
+------------------------------------------------+
| BSP Layer                                      |
|------------------------------------------------|
| board pin map                                  |
| i2c / i2s / spi / lcd bus resources            |
| gpio resources                                 |
| external chip addresses / enable pins          |
| no external chip business ability              |
+-------------------------+----------------------+
                          |
                          | bus handle / pin config
                          v
+------------------------------------------------+
| Service Layer                                  |
|------------------------------------------------|
| ButtonService  -> raw button action            |
| NetworkService -> network snapshot/event       |
| TimeService    -> PCF85063/time snapshot       |
| SensorService  -> SHTC3/sensor snapshot        |
| DisplayService -> LCD/LVGL display ability     |
| AudioService   -> ES7210/ES8311 input/output   |
| SRService      -> wake/vad/turn pcm/event      |
| AIService      -> session/turn/cloud/playback  |
+-------------------------+----------------------+
                          |
                          | service callback
                          v
+------------------------------------------------+
| AppEventBus                                    |
|------------------------------------------------|
| small typed events, no business decisions      |
+-------------------------+----------------------+
                          |
                          v
+------------------------------------------------+
| AppCore / Product State Machine                |
|------------------------------------------------|
| app_input_policy                               |
| app_ai_flow                                    |
| app_data_flow                                  |
| app_nav_flow                                   |
|                                                |
| Owns product decisions:                        |
| - what button means now                        |
| - what SR event means now                      |
| - what AI event means now                      |
| - when to refresh UI                           |
+-------------------------+----------------------+
                          |
                          | view model / UI command
                          v
+------------------------------------------------+
| UI Layer                                       |
|------------------------------------------------|
| PageManager                                    |
| Home / Game / Info                             |
| Footer / ChatOverlay                           |
| Status bar                                     |
|                                                |
| Only render current model                      |
+------------------------------------------------+
```

## 9. 关键管理原则

### 9.1 单向依赖

依赖方向固定为：

```text
app_application -> service -> bsp
```

禁止反向依赖：

```text
Service 不能 include app_application。
Service 不能 call app_ui。
Service 不能直接做页面策略。
UI 不应直接 call service 的动作接口。
```

Service 通过注册 callback 通知 AppCore 是合理的。

### 9.2 事件只描述事实，不描述策略

事件命名应描述事实：

```text
BUTTON_SINGLE_CLICK
NETWORK_CONNECTED
SR_WAKE_WORD
SR_SPEECH_END
AI_REPLY_TEXT
AI_DONE
```

不应描述策略：

```text
GO_TO_HOME_BECAUSE_AI_END
SUBMIT_AI_TURN_NOW
SHOW_ERROR_AND_RESET
```

策略由 AppCore 决定。

### 9.3 Snapshot 是状态，Event 是边沿

统一模型：

```text
Event:
  发生了一件事，只触发一次。

Snapshot:
  当前状态，随时可读。
```

例如：

```text
SR_SERVICE_EVENT_SPEECH_END
  -> 一次性事件。

sr_service_snapshot_t.current_bytes
sr_service_snapshot_t.state
  -> 当前状态。
```

UI 应主要显示 snapshot；AppCore 用 event 做业务决策。

### 9.4 Service 内部可以有任务模型，但不能有产品业务

SRService 可以有：

```text
feed task
detect task
turn buffer
state machine
```

AIService 可以有：

```text
worker task
command queue
generation
session/turn state
```

这些是 service 内部技术状态机。

但以下属于产品业务，不应散落在 Service：

```text
AI active 时 BOOT 长按表示结束会话。
Wake 后要显示 Footer。
speech_end 后要不要提交 turn。
error 后页面怎么显示。
```

### 9.5 BSP 只提供板级资源，不提供外设业务

BSP 的长期边界应为：

```text
BSP:
  管 ESP32 自身外设资源、引脚、总线、板级配置。

Service:
  管外接芯片初始化、能力封装、资源租约和 snapshot。
```

避免 BSP 变成第二个 Service 层：

```text
不推荐：
  bsp_shtc3_read_temperature()
  bsp_rtc_get_time()
  bsp_audio_record()
  bsp_audio_play()

推荐：
  bsp_i2c_bus_get()
  bsp_i2s_bus_get()
  bsp_board_get_config()
  bsp_gpio_set_level() 或极薄板级 GPIO helper
```

对于 audio 相关模块，推荐长期收敛为：

```text
BSP:
  - I2S TX/RX bus 初始化和 handle 提供。
  - I2C bus handle 提供。
  - ES7210 / ES8311 I2C 地址。
  - PA_EN pin。

AudioService / audio_codec backend:
  - ES7210 ADC 初始化。
  - ES8311 DAC 初始化。
  - input open/read/close。
  - output open/write/close。
  - volume。
```

这样 BSP 只因板级资源变化而变化，Service 只因外设能力和业务能力变化而变化。



## 10. 推荐业务流

### 10.1 上电启动

```text
app_core_start()
  |
  +-- init EventBus
  +-- init UI
  +-- init Service modules
  +-- register callbacks
  +-- load initial snapshots
  +-- show Home
  +-- start periodic/async services
  +-- event loop
```

建议 `app_core_start()` 只保留装配逻辑，避免塞入大量业务细节。

### 10.2 Button flow

```text
ButtonService
  |
  v
APP_EVENT_BUTTON
  |
  v
app_input_policy_handle_button()
  |
  +-- BOOT single -> nav next
  +-- BOOT double -> nav home
  +-- BOOT long
  |     |
  |     +-- AI inactive -> ai_service_activate()
  |     +-- AI active   -> ai_service_end()
  |
  +-- KEY -> page_manager_handle_key_button()
```

KEY 不再进入 AIService 对话逻辑。

### 10.3 SR + AI flow

```text
SRService
  |
  +-- WAKE_WORD
  |     |
  |     v
  |   app_ai_flow_handle_wake()
  |     |
  |     +-- AI inactive -> ai_service_activate()
  |     +-- AI active   -> ignore
  |
  +-- SPEECH_START
  |     |
  |     v
  |   app_ai_flow_handle_speech_start()
  |     |
  |     +-- Footer: Listening / Recording
  |
  +-- SPEECH_END / TIMEOUT
        |
        v
      app_ai_flow_submit_sr_turn()
        |
        +-- sr_service_take_turn_audio()
        +-- ai_service_submit_pcm_turn()
        +-- sr_service_release_turn_audio()
```

### 10.4 AI event flow

```text
AIService event callback
  |
  v
APP_EVENT_AI_*
  |
  v
app_ai_flow_handle_ai_event()
  |
  +-- THINKING
  |     +-- sr_service_set_ai_state(THINKING)
  |     +-- Footer: Thinking
  |
  +-- SPEAKING
  |     +-- sr_service_set_ai_state(SPEAKING)
  |     +-- sr_service_set_playback_active(true)
  |     +-- Footer: Speaking
  |
  +-- REPLY_TEXT
  |     +-- ai_service_get_snapshot()
  |     +-- Footer: text
  |
  +-- LISTENING
  |     +-- sr_service_set_ai_state(LISTENING)
  |     +-- sr_service_set_playback_active(false)
  |     +-- Footer: Listening
  |
  +-- DONE
        +-- sr_service_set_ai_state(IDLE)
        +-- Footer close/done
```

### 10.5 Data flow

```text
SensorService update
  -> APP_EVENT_SENSOR_UPDATED
  -> AppCore get snapshot
  -> app_ui_set_sensor_snapshot()
  -> refresh current page if data-bound

TimeService update
  -> APP_EVENT_TIME_UPDATED
  -> AppCore get snapshot
  -> app_ui_set_time_snapshot()
  -> refresh status bar + current page

NetworkService update
  -> APP_EVENT_NETWORK_UPDATED
  -> AppCore get snapshot
  -> app_ui_set_network_snapshot()
  -> if connected: time_service_on_network_connected()
  -> if disconnected: time_service_on_network_disconnected()
```

该逻辑可以保留，但建议后续从 `app_core.c` 拆成 `app_data_flow.c`，降低主文件复杂度。

## 11. 推荐文件组织

### 11.1 app_application

建议最终组织为：

```text
components/app_application/
  include/
    app_application.h
    app_events.h
    app_types.h

  src/
    app_core.c
    app_event_bus.c
    app_page_manager.c

    app_flow/
      app_input_policy.c
      app_ai_flow.c
      app_data_flow.c
      app_nav_flow.c

    app_ui/
      app_ui.c
      app_footer_bar.c
      home/
      game/
      info/
      chat/
```

职责：

```text
app_core.c:
  只负责 init、注册 callback、event loop 分发。

app_input_policy.c:
  按钮语义。

app_ai_flow.c:
  SR / AI 编排。

app_data_flow.c:
  sensor / time / network 更新。

app_nav_flow.c:
  页面导航封装。
```

如果暂时不想新增太多文件，也至少在 `app_core.c` 内按这些 section 管理。

### 11.2 bsp

建议组织为：

```text
components/bsp/
  include/
    bsp_board.h
    bsp_pins.h
    bsp_i2c.h
    bsp_i2s.h
    bsp_gpio.h
    bsp_display_bus.h

  src/
    bsp_board.c
    bsp_pins.c
    bsp_i2c.c
    bsp_i2s.c
    bsp_gpio.c
    bsp_display_bus.c
```

职责：

```text
bsp_board:
  板级配置入口，提供外设地址、pin map 和资源查询。

bsp_i2c / bsp_i2s / bsp_display_bus:
  只初始化和提供总线资源，不初始化具体外接芯片业务能力。

bsp_gpio:
  提供必要的板级 GPIO 基础控制，例如 enable pin。
```

原则：

```text
BSP public header 可以暴露 board config 和 bus handle。
BSP 不暴露 audio/sensor/time/display 业务接口。
外接芯片 driver/backend 放在对应 Service 或 Service 私有后端中。
```

### 11.3 service

建议组织为：

```text
components/service/
  include/
    button_service.h
    network_service.h
    time_service.h
    sensor_service.h
    audio_service.h
    sr_service.h
    ai_service.h

  src/
    button_service.c
    network_service.c
    time_service.c
    sensor_service.c
    audio_service.c
    sr_service.c
    ai_service.c
    ai_service_worker.c
```

原则：

```text
每个 service 一个 public header。
复杂 service 可以有 private worker/header。
public header 不暴露内部任务模型。
```

## 12. 推荐架构模式

### 12.1 Facade Service

每个 service 对外是一个 facade：

```text
init / start / stop
action API
snapshot API
callback event
```

示例：

```c
esp_err_t ai_service_init(...);
esp_err_t ai_service_start(void);
esp_err_t ai_service_activate(void);
esp_err_t ai_service_submit_pcm_turn(...);
void ai_service_get_snapshot(ai_service_snapshot_t *out);
```

### 12.2 Event-driven AppCore

所有外部变化统一进入 AppEventBus：

```text
button callback
sensor callback
network callback
time callback
sr callback
ai callback
```

AppCore 是唯一 event reducer。

### 12.3 Snapshot Projection UI

UI 不直接做业务判断，只投影 view model / snapshot：

```text
AppCore reads service snapshots
  -> builds app / ui model
  -> UI renders
```

### 12.4 Worker for blocking/serial IO

阻塞、耗时、串行的事情放 worker：

```text
AIService worker:
  WebSocket connect / send / recv / playback

NetworkService worker:
  provisioning / portal / Wi-Fi command

SRService tasks:
  feed / detect

SensorService task:
  periodic sensor read
```

AppCore 不阻塞。

## 13. 简化方向

### 13.1 每个模块只保留一个 owner

```text
板级 pin / bus owner:
  BSP

麦克风 input 业务使用方:
  SRService

AI session owner:
  AIService

页面 owner:
  PageManager

业务编排 owner:
  AppCore

硬件音频 owner:
  AudioService
```

只要一个资源有两个 owner，复杂度就会上升。

例如取消 KEY 录音逻辑，就是减少 owner：

```text
旧：
  AIService 可以录音。
  SRService 也要录音。

新：
  只有 SRService 录音。
```

### 13.2 不保留两套路径

应避免长期并存：

```text
KEY 录音路径
SR VAD 录音路径
fixed 3s 录音路径
hold 录音路径
```

长期只保留：

```text
SR turn PCM 主路径。
smoke/test 路径用宏隔离。
```

### 13.3 AppCore 决策集中

避免：

```text
SRService 里判断 AI active 后直接调用 AIService。
AIService 里判断 KEY 行为。
UI 里判断 network 后调用 time sync。
```

统一放到 AppCore flow。

### 13.4 状态语义要少且稳定

AIService 建议只保留：

```text
IDLE
LISTENING
THINKING
SPEAKING
ERROR
```

SRService 建议只保留：

```text
DISABLED
WAKE_LISTENING
AI_LISTENING
SPEECH_ACTIVE
PLAYBACK_GUARD
PAUSED
ERROR
```

不要新增能用 message/event 表达的状态，例如 `CONNECTING / RECORDING / RECONNECTING`。

## 14. 后续落地顺序建议

建议按以下顺序落地，避免一次性大改导致难以验证：

```text
1. 先收敛 BSP 边界：
   - BSP 只保留 pin map、board config、I2C/I2S/SPI/LCD bus、GPIO resource。
   - 外接芯片初始化和能力封装迁移到对应 Service。
   - 确保每条物理总线只由 BSP 初始化一次。

2. 再收敛 AIService / SRService 主链路：
   - KEY 不再触发 AIService。
   - SRService 成为唯一麦克风 turn PCM owner。
   - AIService 只接收完整 PCM turn。

3. 再收敛 AIService 状态语义：
   - active=false + IDLE。
   - active=true + LISTENING。

4. 再拆 AppCore flow：
   - input policy。
   - ai flow。
   - data flow。
   - nav flow。

5. 再优化 UI view-model：
   - Footer model。
   - Info model。
   - Home model。

6. 最后拆 AIService worker：
   - 确保行为测试稳定后，再做结构拆分。
```

## 15. 总结

建议把项目明确收敛成：

```text
BSP 提供板级资源、总线和 pin config。
Service 提供外接芯片能力和 snapshot。
AppCore 作为唯一产品状态机解释事件。
UI 只渲染 AppCore 给出的模型。
AIService 管云端会话。
SRService 管语音输入。
AudioService 管音频硬件能力。
```

这样架构最简单、职责最清晰，也最适合后续多人按模块开发。
