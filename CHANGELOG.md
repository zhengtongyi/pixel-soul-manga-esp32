# CHANGELOG

## v0.6-rtc-shtc3

### 新增

- 新增统一 I2C Master Bus：SCL=14, SDA=13, 400kHz，基于 ESP-IDF v5 `i2c_master` API。
- 新增 `app_i2c_bus` 模块：统一 I2C 总线生命周期管理，支持 add_device/read/write/write_read/read_reg/write_reg。
- 新增 SHTC3 温湿度驱动：CRC-8 校验（poly 0x31）、wake/measure/sleep 周期、可配置温度补偿偏移。
- 新增 `app_sensor_service`：独立 FreeRTOS task 每 3s 采样、mutex 保护 snapshot、可降级初始化。
- 新增 PCF85063 RTC 驱动：BCD 编解码、VL bit 检测、时间有效性验证。
- 新增 `app_time_service`：系统时间为唯一运行期出口，PCF85063 冷启动兜底，SNTP 在线校准。
- 新增 `app_sensor_types.h` / `app_sensor_types.c`：传感器状态枚举和 snapshot 类型。
- 新增 `app_time_types.h` / `app_time_types.c`：时间同步源枚举和 snapshot 类型。
- 新增 `APP_EVENT_SENSOR_UPDATED` / `APP_EVENT_TIME_UPDATED` 事件驱动 UI 更新。
- Home 页温度、湿度、时间卡片不再使用硬编码，全部读取实时 snapshot。
- Info 页 Sensor 行显示真实传感器状态（xx.xC / xx% 或 N/A / Error）。

### 变更

- `app_core_start()` 编排变更：I2C → Sensor → Time 顺序初始化，均支持降级。
- `dispatch_event()` 新增 `APP_EVENT_SENSOR_UPDATED` / `APP_EVENT_TIME_UPDATED` 处理器。
- `APP_EVENT_NETWORK_UPDATED` 处理器新增联网后 `app_time_service_on_network_connected()` 调用。
- `app_ui` 新增 `app_ui_set_sensor_snapshot()` / `app_ui_set_time_snapshot()` 和对应 getter。
- `CMakeLists.txt` 更新：`app_common` 新增 sensor/time types，`app_service` 新增 I2C/SHTC3/PCF85063 源文件。

### 决策

- 系统时间为唯一运行期出口，PCF85063 仅冷启动兜底，SNTP 仅在线校准。
- I2C / 传感器 / RTC 任一初始化失败，系统以降级模式运行，不阻塞、不崩溃。
- UI 只消费 snapshot，不直接访问硬件或服务层。
- SNTP 回调中检测 RTC 偏差 >2s 且距上次写入超过 10 分钟才写回 RTC。

### 验证

- 实机验证通过：SNTP 同步成功，Home 时间同步显示正常。
- SHTC3 温湿度读取成功，Home / Info 均可同步显示。
- 软复位后 PCF85063 可快速恢复系统时间。

## v0.5-interaction

### 新增

- 新增 Async NetworkService：command queue + FreeRTOS task + event bus 异步架构。
- 新增 AP Wi-Fi 配网门户：captive portal DNS + HTTP server + 配网页。
- 新增 NVS Wi-Fi 凭据持久化：存储/加载/清除，重启自动连接。
- 新增 Info 页 KEY 长按 3 秒进入配网（`APP_BUTTON_ACTION_VERY_LONG_PRESS`），仅 Info 页生效。
- 新增 `app_page_manager_get_current_page()` API。
- 新增配网页 `/status` 轮询机制：前端 `pollStatus()` 每 1s 轮询直到 connected/failed。
- 新增 AI Footer / ChatOverlay 交互模型。
- 新增唤醒词入口：默认“你好，小智”。
- 新增 WakeWordService 架构说明。
- 新增 FooterBar 长文本显示策略：截断、分段轮播、水平滚动。
- 新增 AI_ACTIVATE 统一事件入口。
- 新增 ChatOverlay 状态机。
- 新增 FooterBar 全局底栏实现，支持默认页面提示与 AI Footer 文本显示。
- 新增 Home / Game / Info 三主页面静态 1bit UI。

### 变更

- `handle_start()` 保存凭据连接失败后自动 fallback 到配网模式。
- Portal `/connect` 前端协议修正：`data.status === 'connecting'` 替代 `data.success`。
- `connect_sta_wifi()` 失败时调用 `app_network_portal_set_connect_status("failed")`。
- KEY 3 秒配网编排放在 `app_core` 而非 `PageManager`，避免跨模块耦合。
- Refined event-driven architecture from responsibility-chain handling to explicit dispatching.
- ButtonService now reports raw app-level button events only.
- AppCore now maps BOOT button actions to navigation / AI activation business events.
- PageManager and ChatOverlayController now expose explicit action APIs.

### 移除

- Removed old button-derived business events:
  - APP_EVENT_KEY_SHORT
  - APP_EVENT_KEY_LONG
  - APP_EVENT_BOOT_NEXT_PAGE
  - APP_EVENT_BOOT_HOME
  - APP_EVENT_BOOT_AI_CHAT

- 页面结构从 `Home / Chat / Game / Info` 调整为 `Home / Game / Info + AI Footer`。
- `BOOT` 交互更新为：单击下一页、双击 Home、长按 AI。
- `KEY` 更新为页面内操作键。
- 事件模型收口为 `APP_EVENT_BUTTON` 原始输入事件，以及 `APP_EVENT_NAV_NEXT_PAGE`、`APP_EVENT_NAV_HOME`、`APP_EVENT_AI_ACTIVATE` 业务事件。
- ChatOverlay Mock 流程同步为 `LISTENING -> UPLOADING -> THINKING -> SPEAKING -> AI_REPLY_TEXT -> DONE`。
- 收敛 components 结构：应用公共层、应用服务层、UI 层和 display 层分离。
- 云端协议补充 `display_text` / `speak_text` 长度约束。
- 验收标准新增唤醒词、Footer 状态、长文本显示与按键冲突规则。
- 风险清单新增唤醒词误触发、麦克风资源争用、Footer 滚动性能风险。

### 决策

- 独立 Chat 页面不进入 MVP。
- AI 对话以底部 Footer Overlay 呈现。
- 唤醒词与 BOOT 长按进入同一套 AI 激活流程。
- Footer 长文本滚动不强制进入 P0，P0 可截断，P1 可分段轮播，P2 再实现滚动。

## v0.4-cn

- 将核心架构文档中文化，便于后续仓库维护和开发协作。
- 新增/更新中文版本：README、AGENTS、PRD、TECHNICAL_DESIGN、CLOUD_ARCHITECTURE、CLOUD_PROTOCOL、CLOUD_API、UI_SPEC、ACCEPTANCE、RISK_REGISTER、DECISIONS。
- 明确：项目不以小智作为目标 AI 后端，改为自研 Pixel Soul Cloud。
- 明确：P0 使用 MockAIClient，P3 使用 CustomCloudAIClient。
- 明确：ESP32 固件端不得保存第三方 AI API Key。

## v0.3

- 新增自研云端架构、云端协议与 API 草案。
- 将真实 AI 目标切换为 CustomCloudAIClient + Pixel Soul Cloud。

## v0.2

- 新增设备端技术架构与风险登记。
- 明确采用 espressif/button。
- 明确 AIClient 抽象和 MockAIClient 分阶段策略。

## v0.1

- 冻结 MVP PRD、UI 规范、验收标准和初版文档包。
