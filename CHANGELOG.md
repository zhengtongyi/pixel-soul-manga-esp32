# Changelog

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

---

## Day 2 - Product App Shell

### Added

- Added `app_types` for shared application types.
- Added `app_event_bus` with FreeRTOS Queue based event dispatching.
- Added `app_button_service` using `espressif/button`.
- Added `app_display_service` for RLCD + LVGL initialization.
- Added `app_ui` with persistent shell layout.
- Added `app_page_manager` for Home / Chat / Game / Info navigation.
- Added `app_core` as the product application entry module.

### Changed

- Simplified `app_main.c` to start the production app through `app_core_start()`.
- Moved page type definitions out of UI layer.
- Improved LVGL lock handling by returning lock success/failure.

### Verified

- Build passed.
- Flash succeeded.
- App partition has sufficient free space.
- Day 2 page navigation is ready for Day 3 UI development.
