# 架构决策记录（ADR）

| 字段 | 内容 |
|---|---|
| 文档版本 | v0.4-cn |
| 状态 | 中文决策基线 |

## ADR-001：采用 1bit 原生 UI

**决策**：UI 按 400×300 横屏 1bit 黑白屏设计，不依赖灰阶、阴影、渐变、透明。

**原因**：官方 Demo 最终会将 LVGL 输出二值化，灰阶效果不可控。1bit 原生设计能降低实机落差。

## ADR-002：MVP 页面为 Home / Chat / Game / Info

**决策**：MVP 固定四页，不做 Settings。

**原因**：两键设备不适合复杂设置。Info 更适合显示设备诊断信息。复杂配置通过手机 SoftAP/Web 完成。

## ADR-003：BOOT_KEY 全局规则

**决策**：BOOT 短按返回上一级，长按进入 Chat，双击返回 Home。

**原因**：为两键设备提供统一、可记忆的系统级导航逻辑。

## ADR-004：底层按键采用 `espressif/button`

**决策**：按键短按、长按、双击、消抖由 `espressif/button` 负责，项目封装 ButtonService。

**原因**：避免重复造轮子，降低误触风险，项目重点放在事件和页面逻辑。

## ADR-005：采用 EventBus

**决策**：所有输入源转换为 AppEvent，通过 EventBus 分发。

**原因**：降低按键、页面、AI、传感器、音频之间的耦合，方便 Mock 与真实实现替换。

## ADR-006：P0 使用 MockAIClient

**决策**：P0 阶段 Chat 使用 MockAIClient，不依赖真实云端。

**原因**：确保产品壳和交互框架先落地，避免 AI 链路阻塞项目起步。

## ADR-007：真实 AI 后端采用自研 Pixel Soul Cloud

**决策**：不以小智作为目标 AI 后端。真实 AI 接入由 CustomCloudAIClient 对接自研 Pixel Soul Cloud。

**原因**：提升项目独立性和全栈价值；避免固件直接持有第三方 API Key；让 ASR/LLM/TTS 可替换。

## ADR-008：AIClient 抽象

**决策**：ChatController 不直接感知 Mock 或 Cloud，统一通过 AIService / AIClient。

**原因**：保证 P0 Mock 与 P3 真实云端兼容，避免重写 Chat UI 和状态机。

## ADR-009：AudioService 统一音频

**决策**：Game 音效、Chat TTS、Mic 录音都必须通过 AudioService。

**原因**：避免多个模块争用 ES8311 / ES7210，便于音频资源互斥和状态管理。

## ADR-010：云端分阶段实现

**决策**：Cloud P0 Mock，Cloud P1 文本 LLM，Cloud P2 非流式语音，Cloud P3 流式语音。

**原因**：自研云端复杂度高，必须渐进验证协议、文本、音频、流式能力。

## ADR-011：固件不得保存第三方 AI API Key

**决策**：第三方 ASR/LLM/TTS API Key 只保存在云端。

**原因**：降低泄露风险，方便服务商切换和成本控制。

## ADR-012：禁止整屏复杂图片作为 UI 主体

**决策**：UI 以 LVGL primitives、小图标、小 sprite 为主。

**原因**：整屏 bitmap 占用大、动态更新困难，且 1bit 实机效果不稳定。
