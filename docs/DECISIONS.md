# 架构决策记录 v0.5-interaction

## ADR-001：采用 ESP-IDF + LVGL

状态：Accepted

原因：ESP-IDF 是 ESP32-S3 官方开发框架，LVGL 适合构建设备 UI。项目采用 LVGL primitives + 1bit 视觉规范，不依赖复杂灰阶图片。

## ADR-002：按键采用 espressif/button 组件

状态：Accepted

原因：该组件提供消抖、短按、长按、双击等成熟能力。项目层只封装 ButtonService，不重复造轮子。

## ADR-003：采用事件驱动架构

状态：Accepted

原因：按键、传感器、AI、音频、页面状态均通过 EventBus 统一分发，降低耦合。

## ADR-004：采用自研 Pixel Soul Cloud

状态：Accepted

原因：不接入小智，改为自研云端，提升项目完整性和求职展示价值。ESP32 端通过 CustomCloudAIClient 对接云端。

## ADR-005：P0 使用 MockAIClient

状态：Accepted

原因：真实云端 AI 与音频链路复杂度高，P0 先通过 MockAIClient 验证 UI、状态机与交互闭环。

## ADR-006：Chat 不作为独立页面

状态：Accepted

原因：v0.5 将 Chat 改为全局 AI Footer / ChatOverlay。这样更适合 400×300 1bit 屏和两键交互，也避免完整聊天页占用主屏空间。

## ADR-007：BOOT 交互改为单击下一页、双击 Home、长按 AI

状态：Accepted

原因：BOOT 成为全局导航/AI 键，用户心智更简单：单击浏览页面，双击回主页，长按对话。

## ADR-008：KEY 只作为页面内操作键

状态：Accepted

原因：KEY 不承担全局导航，避免两个按键职责混乱。Game 页中 KEY 用于得分和连击，其他页面 P0 暂不定义。

## ADR-009：新增唤醒词入口

状态：Accepted

原因：唤醒词让设备更像真正的 AI 桌宠。默认唤醒词为“你好，小智”，行为等同于 BOOT 长按。后续可配置为“你好，像素魂”。

## ADR-010：唤醒词与 BOOT 长按统一为 AI_ACTIVATE

状态：Accepted

原因：ChatOverlayController 不应关心 AI 激活来源。BOOT 长按与唤醒词都转换为 APP_EVENT_AI_ACTIVATE。

## ADR-011：Footer 长文本采用渐进策略

状态：Accepted

原因：Footer 空间有限，滚动文本可能带来刷新压力。P0 截断、P1 分段轮播、P2 再实现水平滚动。

## ADR-012：display_text 与 speak_text 分离

状态：Accepted

原因：屏幕显示文本需要短，语音播报文本可以更自然。云端必须返回 display_text 和 speak_text 两类文本。

