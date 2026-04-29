# CHANGELOG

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
