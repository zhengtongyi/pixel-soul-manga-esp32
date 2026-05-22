# AppApplication 模块说明

## 1. 模块定位

`AppApplication` 是设备侧产品编排层。它不直接驱动硬件，也不实现 Audio、SR、WebSocket 或 cloud_new 协议细节，而是把按键、页面、Footer、Service snapshot 和 AI 状态组织成用户可感知的产品行为。

当前主链路：

```text
Button / Service callback
  -> AppEventBus
  -> AppCore dispatch
  -> app_*_flow
  -> PageManager / UI model / Service narrow API
  -> Home / Game / Info / AI Footer
```

AppApplication 负责：

- 启动 Display、Audio、Network、Sensor、Time、SD、AI、Button 等服务。
- 把 ButtonService / SensorService / TimeService / NetworkService / AIService 回调转换为 `AppEvent`。
- 通过 `PageManager` 统一管理 `Home / Game / Info` 页面切换。
- 把 Service snapshot 投影成 `app_*_model_t`，再交给 UI 渲染。
- 维护 AI Footer 的产品态展示，例如 `LISTENING / THINKING / SPEAKING / ERROR`。
- 承接少量页面业务，例如 Game 计分、Info 页隐藏配网入口。

AppApplication 不负责：

- 不直接操作底层驱动。
- 不实现 AudioService 输入/输出 token、SR AFE/VAD、WebSocket 收发或 cloud_new 协议。
- 不让页面绕过 `PageManager` 切换。
- 不让 UI 直接读取 Service snapshot。
- 不直接消费 `SR_SERVICE_EVENT_*`；SR 事件由 `AIService` 消费和过滤。

## 2. 文件边界

```text
components/app_application/include/
components/app_application/src/app_core.c
components/app_application/src/app_event_bus.c
components/app_application/src/app_flow/
components/app_application/src/app_ui/
```

| 文件 | 职责 |
| --- | --- |
| `include/app_application.h` | App 对外启动入口。 |
| `include/app_core.h` / `src/app_core.c` | 初始化服务、注册回调、运行 App 主事件循环。 |
| `include/app_events.h` | AppEvent 类型定义。 |
| `include/app_event_bus.h` / `src/app_event_bus.c` | App 层事件队列，统一串行化回调输入。 |
| `src/app_flow/app_input_policy.c` | BOOT / KEY 的产品语义分发。 |
| `src/app_flow/app_nav_flow.c` | 页面导航 flow。 |
| `src/app_page_manager.c` | 当前页面状态和页面切换。 |
| `src/app_flow/app_data_flow.c` | Service snapshot 到 UI ViewModel 的投影。 |
| `src/app_flow/app_ai_flow.c` | AI active 开关和 AI Footer 状态编排。 |
| `src/app_flow/app_game_flow.c` | Game 页计分业务。 |
| `include/app_view_models.h` | Home / Game / Info / Footer 的 UI model。 |
| `src/app_ui/` | 页面、Footer、字体和图片渲染。 |

建议源码阅读顺序：

```text
1. app_core.c
   -> 看初始化顺序和主循环。

2. app_events.h / app_event_bus.c
   -> 看 App 层有哪些事件，以及事件如何排队。

3. app_input_policy.c
   -> 看 BOOT / KEY 如何映射成产品行为。

4. app_nav_flow.c / app_page_manager.c
   -> 看页面如何切换。

5. app_data_flow.c / app_view_models.h
   -> 看 Service snapshot 如何变成 UI model。

6. app_ai_flow.c
   -> 看 AI Footer 如何跟随 AIService 事件变化。

7. app_ui/
   -> 最后看具体页面怎么渲染 model。
```

## 3. 启动模型

`app_application_start()` 只转到 `app_core_start()`。真正的启动顺序集中在 `app_core.c`，这样可以一眼看出 App 依赖哪些服务，以及事件循环从哪里开始。

```text
app_application_start()
  -> app_core_start()
  -> app_event_bus_init()
  -> display_service_init()
  -> app_ui_init()
  -> sensor_service_init(callback)
  -> time_service_init(callback)
  -> sd_service_init()
  -> app_page_manager_init()
  -> audio_service_init()
  -> network_service_init(callback)
  -> ai_service_init(callback)
  -> ai_service_start()
  -> button_service_init(callback)
  -> app_data_flow_load_initial_snapshots()
  -> app_game_flow_init()
  -> app_ui_show_page(Home)
  -> sensor/time/network start
  -> while true: receive AppEvent -> dispatch_event() -> app_ai_flow_poll()
```

几个关键点：

- EventBus、Display 和 UI 先初始化，保证后续状态有地方投递和展示。
- Sensor / Time / SD 初始化失败只记录 warning，主 App 仍可启动。
- Audio、Network、AI、Button 是当前主链路依赖，失败会阻止 App 继续启动。
- 初始 snapshot 会先投影到 UI model，再显示 Home 页面。
- 主循环用 `app_event_bus_receive()` 串行消费事件，避免多个 callback 直接并发操作 UI 或业务状态。

## 4. AppEventBus 模型

App 层用 `AppEventBus` 把外部回调收口成单一事件流。Button、Sensor、Time、Network、AIService 回调只负责投递事件，不直接做页面切换、UI 更新或耗时业务。

```text
ButtonService callback
SensorService callback
TimeService callback
NetworkService callback
AIService callback
  -> app_event_bus_post(AppEvent)
  -> app_core dispatch_event()
  -> app_input_policy / app_data_flow / app_ai_flow / app_nav_flow
  -> PageManager / UI model / Service narrow API
```

主要事件来源：

| 来源 | AppEvent | 后续处理 |
| --- | --- | --- |
| ButtonService | `APP_EVENT_BUTTON` | `app_input_policy_handle_button()` |
| SensorService | `APP_EVENT_SENSOR_UPDATED` | `app_data_flow_handle_event()` |
| TimeService | `APP_EVENT_TIME_UPDATED` | `app_data_flow_handle_event()` |
| NetworkService | `APP_EVENT_NETWORK_UPDATED` | `app_data_flow_handle_event()` |
| AIService | `APP_EVENT_AI_IDLE/LISTENING/THINKING/SPEAKING/REPLY_TEXT/DONE/ERROR` | `app_ai_flow_handle_event()` |

`app_event_bus_post()` 会补齐事件时间戳，并将事件写入 FreeRTOS queue。如果队列满，会丢弃事件并打印日志。Sensor/Time 这类高频刷新事件使用 debug 日志，避免刷屏。

## 5. 输入策略模型

`app_input_policy.c` 是按键产品语义的集中入口。ButtonService 只告诉 App “哪个按键发生了什么动作”，App 层再决定这个动作在当前产品里代表什么。

```text
APP_EVENT_BUTTON
  -> button.id == BOOT
       single click  -> 下一页
       double click  -> 回 Home
       long press    -> AI active 开关

  -> button.id == KEY
       Info + very long press -> 重置 Wi-Fi 并进入配网
       otherwise              -> 页面业务
```

### 5.1 BOOT_KEY

BOOT 只负责系统导航和 AI 会话入口/退出：

| 动作 | 行为 |
| --- | --- |
| 单击 | `app_nav_flow_next_page()` |
| 双击 | `app_nav_flow_go_home()` |
| 长按，AI 未激活 | `app_ai_flow_activate()` |
| 长按，AI 已激活 | `app_ai_flow_deactivate()` |

BOOT 长按不直接操作 SR、WebSocket 或 Audio output。App 只表达“进入/退出 AI 模式”的产品意图，具体的 SR active、播放停止、session end 和连接关闭由 `AIService` 内部串行处理。

### 5.2 KEY

KEY 默认回到页面业务：

```text
KEY action
  -> Info + very long press
       -> network_service_reset_credentials()
       -> network_service_start_provisioning()
  -> other very long press
       -> ignore
  -> otherwise
       -> app_nav_flow_handle_key_button()
       -> app_game_flow_handle_key_button()
```

当前只有 Game 页消费 KEY 单击、长按和长按保持，用于计分。非 Game 页的普通 KEY 操作会被保留，不触发业务。

## 6. 页面导航模型

页面切换只允许通过 `PageManager`。页面对象和业务 flow 不直接改当前页面状态。

```text
BOOT single:
  Home -> Game -> Info -> Home

BOOT double:
  any page -> Home
```

`app_page_manager.c` 内部维护 `s_current_page`：

```text
switch_to_page(page)
  -> 更新 s_current_page
  -> app_ui_show_page(page)
  -> app_footer_bar_set_page(page)
```

这样页面主体和 Footer 的页面归属保持同步。AI Footer active 时，BOOT 单击/双击仍然可以切换主页面；AI 会话不会因为页面变化自动结束。

数据刷新也通过页面管理收口：

```text
Service snapshot updated
  -> app_data_flow_handle_event()
  -> app_nav_flow_refresh_data_bound_page()
  -> current page is Home or Info ? app_page_manager_refresh() : no-op
```

Game 页主要依赖自身计分 model，不需要每次传感器、时间或网络更新都重绘。

## 7. Snapshot 到 ViewModel 的数据流

UI 不直接依赖 `sensor_snapshot_t`、`network_snapshot_t`、`ai_service_snapshot_t` 等 Service 类型。App 层先读取各 Service snapshot，再投影成 UI 能直接渲染的 model。

```text
Sensor / Time / Network / SD / AI / Audio snapshot
  -> app_data_flow project_service_snapshots()
  -> app_status_model_t
  -> app_home_model_t
  -> app_info_model_t
  -> app_ui_set_status_model()
  -> app_ui_set_home_model()
  -> app_ui_set_info_model()
  -> current page refresh if needed
```

对应 model 定义在 `app_view_models.h`：

| Model | 用途 |
| --- | --- |
| `app_status_model_t` | 顶部状态栏时间和 Wi-Fi 状态。 |
| `app_home_model_t` | Home 页日期、时间、温湿度和宠物时段图。 |
| `app_info_model_t` | Info 页 Wi-Fi、IP、AI、时间、麦克风、SD 卡状态。 |
| `app_game_model_t` | Game 页计分。 |
| `app_footer_model_t` | Footer 页面提示、AI 状态、AI 回复或错误。 |

### 7.1 重要分支

Wi-Fi 和 AI 可用性显示：

```text
network_ready(net)
  -> connected && has_ip
       -> Info AI: Ready / AI state
  -> provisioning/config required
       -> Info AI: Setup Wi-Fi
  -> otherwise
       -> Info AI: Offline
```

Home 宠物图按时间段选择；如果时间无效，默认使用 `STUDY_AM`，避免上电前显示睡眠态：

```text
05:30 - 08:30 -> MORNING
08:30 - 11:30 -> STUDY_AM
11:30 - 13:30 -> LUNCH
13:30 - 17:30 -> STUDY_PM
17:30 - 19:30 -> DINNER
19:30 - 22:00 -> FUN
valid other    -> SLEEP
invalid time   -> STUDY_AM
```

Network 更新时，App 会顺带通知 TimeService：

```text
APP_EVENT_NETWORK_UPDATED
  -> network ready
       -> time_service_on_network_connected()
       -> time_service_refresh_snapshot()
  -> Wi-Fi disconnected or no IP
       -> time_service_on_network_disconnected()
  -> rebuild UI models
  -> refresh status bar and data-bound page
```

这让 TimeService 自己管理 RTC/SNTP 语义，App 只在网络状态变化时告诉它外部条件变了。

## 8. AI Footer 编排模型

`app_ai_flow.c` 负责 AI 模式和 Footer 展示。主路径只通过 `AIService` 的 enabled 状态进入/退出 AI 模式，并消费 `AI_SERVICE_EVENT_*` 更新 Footer；不直接包含 `sr_service.h`，也不直接收发 WebSocket。

```text
BOOT long press
  -> app_ai_flow_activate()
  -> ai_service_set_enabled(true)
  -> Footer: 请说：你好小智

Wake/VAD/cloud/TTS
  -> AIService 内部处理
  -> AI_SERVICE_EVENT_*
  -> app_ai_flow_on_ai_service_event()
  -> app_event_bus_post(APP_EVENT_AI_IDLE/LISTENING/THINKING/SPEAKING/REPLY_TEXT/DONE/ERROR)
  -> app_ai_flow_handle_event()
  -> Footer model update
```

### 8.1 激活和退出

```text
app_ai_flow_activate()
  -> 如果已 active，直接返回
  -> s_app_ai_active = true
  -> ai_service_set_enabled(true)
  -> 成功：Footer 显示唤醒提示
  -> 失败：关闭 enabled，Footer 显示 AI Busy
  -> 刷新运行状态
```

```text
app_ai_flow_deactivate()
  -> s_app_ai_active = false
  -> ai_service_set_enabled(false)
  -> Footer 回页面提示
  -> 刷新运行状态
```

### 8.2 AIService 事件到 Footer

| AIService 事件 | AppEvent | Footer 行为 |
| --- | --- | --- |
| `AI_SERVICE_EVENT_IDLE` | `APP_EVENT_AI_IDLE` | 显示 `AI Ready` 或 `AI Idle`。 |
| `AI_SERVICE_EVENT_LISTENING` | `APP_EVENT_AI_LISTENING` | 显示 `Listening...`。 |
| `AI_SERVICE_EVENT_THINKING` | `APP_EVENT_AI_THINKING` | 显示 cloud/AI 等待文本或 `Thinking...`。 |
| `AI_SERVICE_EVENT_SPEAKING` | `APP_EVENT_AI_SPEAKING` | 显示回复文本。 |
| `AI_SERVICE_EVENT_REPLY_TEXT` | `APP_EVENT_AI_REPLY_TEXT` | 更新回复文本。 |
| `AI_SERVICE_EVENT_DONE` | `APP_EVENT_AI_DONE` | 清 active，关闭 AIService enabled，Footer 回页面提示。 |
| `AI_SERVICE_EVENT_ERROR` | `APP_EVENT_AI_ERROR` | 清 active，关闭 AIService enabled，Footer 显示错误。 |

播放打断、多轮 turn、迟到结果丢弃、cloud busy 恢复和 watchdog 超时都属于 AIService 内部业务。App 层只接收最终投影出来的状态和文本。

`APP_EVENT_AI_INTERRUPT` 当前只作为 App 层保留兼容入口，进入 `app_ai_flow_handle_event()` 后调用 `ai_service_cancel()`。实际播放打断主链路不依赖这个 AppEvent，而是由 `AIService` 内部消费 `SR_SERVICE_EVENT_SPEECH_START`，按 `THINKING/SPEAKING` 状态取消当前 turn，必要时停止播放。

## 9. Game 和 Info 页特殊业务

App 层保留少量页面业务，但不把页面渲染细节混进 flow。

### 9.1 Game 计分

`app_game_flow.c` 拥有 Game 页分数状态：

```text
KEY single / long / long hold
  -> current page == Game ?
       -> merit_count++，最大 999
       -> app_ui_set_game_model()
       -> app_ui_game_show_hit_feedback()
  -> otherwise
       -> log reserved and ignore
```

UI 只渲染 `app_game_model_t` 和 hit feedback，不拥有计分规则。

### 9.2 Info 配网入口

Info 页 KEY 超长按是维护入口：

```text
Info + KEY very long press
  -> network_service_reset_credentials()
  -> network_service_start_provisioning()
```

这个入口放在 App 输入策略里，而不是放在 Info UI 页面里，是为了保持 UI 只展示状态，不直接调用 NetworkService。

## 10. 设计边界和注意事项

当前 App 层边界可以概括为：

```text
Service 层：提供能力、事件和 snapshot。
App 层：解释产品语义，编排页面、Footer 和 Service 窄接口。
UI 层：只渲染 App 提供的 model。
```

需要保持的约束：

- Button callback 只投递 `AppEvent`，不直接操作 UI、音频、网络或 AI。
- LVGL/UI 更新只走 `app_ui_*` 和页面渲染入口。
- 页面切换只走 `PageManager`。
- App 不直接包含或消费 `sr_service.h`；SR 事件由 AIService 消费。
- Footer 只展示 App 投影后的状态，不直接判断 cloud/SR 协议。
- Service snapshot 先在 `app_data_flow.c` 转成 ViewModel，再交给 UI。
- 页面业务如果开始变复杂，应优先放入对应 `app_*_flow.c`，不要下沉到 UI 页面文件。

## 11. 可验证点

文档对应的主要代码路径：

```text
components/app_application/src/app_core.c
components/app_application/include/app_events.h
components/app_application/src/app_event_bus.c
components/app_application/src/app_flow/app_input_policy.c
components/app_application/src/app_flow/app_nav_flow.c
components/app_application/src/app_page_manager.c
components/app_application/src/app_flow/app_data_flow.c
components/app_application/src/app_flow/app_ai_flow.c
components/app_application/src/app_flow/app_game_flow.c
components/app_application/include/app_view_models.h
```

阅读验证建议：

- 从 `app_core_start()` 看启动顺序是否和本文一致。
- 从 `dispatch_event()` 看 AppEvent 是否按本文分发到各 flow。
- 从 `app_input_policy_handle_button()` 看 BOOT / KEY 行为是否和本文一致。
- 从 `project_service_snapshots()` 看 snapshot 到 ViewModel 的投影。
- 从 `app_ai_flow_on_ai_service_event()` 和 `app_ai_flow_handle_event()` 看 AIService 事件如何更新 Footer。

如果只修改本文档，不需要运行固件构建；发布前整体回归仍建议执行 `idf.py build`。
