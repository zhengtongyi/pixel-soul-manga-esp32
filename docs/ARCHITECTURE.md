# Pixel Soul Manga 架构摘要 v0.5-interaction

## 1. 当前架构结论

v0.5 的核心架构是：

```text
Home / Game / Info 三主页面
+ 全局 AI Footer / ChatOverlay
+ BOOT 单击下一页、双击 Home、长按 AI
+ 唤醒词“你好，小智”触发同一 AI 激活流程
+ Pixel Soul Cloud 自研云端
```

## 2. 固件端模块

```text
ButtonService
EventBus
PageManager
FooterBarManager
ChatOverlayController
AIService
MockAIClient
CustomCloudAIClient
AudioService
WakeWordService
UIService
SensorService
RTCService
StorageService
NetworkService
```

## 3. 云端模块

```text
Gateway
Session Manager
Conversation Orchestrator
ASR Adapter
LLM Adapter
TTS Adapter
Device Registry
Persona Config
Logs / Metrics
```

## 4. 最重要的架构边界

- Chat 不作为页面，而是 Footer Overlay。
- 唤醒词和 BOOT 长按统一进入 `APP_EVENT_AI_ACTIVATE`。
- Footer 显示短文本，长文本采用渐进策略。
- AIClient 抽象不变，P0 Mock，P3 Cloud。
- 音频输入由 AudioService 统一仲裁。
- UI 更新只在 LVGL/UI Task 中进行。

