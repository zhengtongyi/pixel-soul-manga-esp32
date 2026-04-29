# Pixel Soul Manga

**Pixel Soul Manga** 是一个基于 ESP32-S3、400×300 横屏 1bit 黑白反射屏、双按键、音频外设与自研云端 AI 的桌面漫画风 AI 宠物终端项目。

当前文档基线：**v0.5-interaction**。

## v0.5 核心变化

本版本将原先的独立 Chat 页面调整为全局 **AI Footer / ChatOverlay**：

- 主页面仅保留：`Home`、`Game`、`Info`。
- `BOOT` 单击：下一页。
- `BOOT` 双击：返回 Home。
- `BOOT` 长按：打开底部 AI Footer，进入 `LISTENING...`。
- 新增唤醒词入口：默认唤醒词为“你好，小智”，触发逻辑等同于 `BOOT` 长按。
- AI 回复显示在底部 Footer 中，长文本采用截断、分段轮播或滚动显示策略。
- `KEY` 根据当前页面执行页面内操作：Game 页得分/连击，Home/Info/AI Footer 在 P0 暂无操作。

## 文档目录

```text
README.md
AGENTS.md
CHANGELOG.md
docs/
  PRD.md
  TECHNICAL_DESIGN.md
  UI_SPEC.md
  ACCEPTANCE.md
  CLOUD_ARCHITECTURE.md
  CLOUD_PROTOCOL.md
  CLOUD_API.md
  DECISIONS.md
  RISK_REGISTER.md
  ARCHITECTURE.md
  diagrams/
```

## 推荐开发顺序

1. P0：固件产品壳闭环：DisplayService、ButtonService、EventBus、PageManager、AI Footer Mock。
2. P1：接入真实本地外设数据：RTC、SHTC3、Info 状态。
3. P2：音频与唤醒词：ES8311、ES7210、WakeWordService、Footer 文本轮播/滚动。
4. P3：自研云端 AI：CustomCloudAIClient + Pixel Soul Cloud。

## 文档状态

v0.5-interaction 是新的交互基线。后续开发、Codex 协助与代码评审应以本版本文档为准。

## Current Status

- 固件主页面已收口为 `Home / Game / Info`，仓库内不保留有效独立 Chat 页面逻辑。
- `FooterBar` 已作为全局底栏组件工作：默认显示页面操作提示，AI 激活时切换为 AI Footer。
- `ChatOverlayController` 已接入 BOOT 长按，P0 Mock 流程为 `LISTENING -> UPLOADING -> THINKING -> SPEAKING -> AI 文本 -> DONE`。
- Home/Game/Info 已具备 1bit 静态 UI；Game 页 KEY 单击/长按可触发功德增长与木鱼 hit/idle 反馈。
