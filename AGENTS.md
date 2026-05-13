# AGENTS.md

本文件面向 Codex、AI 编码助手与后续开发工程师。优先使用中文回复。

## 使用方式

开发时优先读取：

1. `docs/PRD.md`
2. `docs/TECHNICAL_DESIGN.md`
3. `docs/UI_SPEC.md`
4. `docs/ACCEPTANCE.md`
5. `docs/CLOUD_PROTOCOL.md`

## 项目上下文

Pixel Soul Manga 是一个 ESP32-S3 桌面 AI 宠物终端：

- 屏幕：400×300 横屏，1bit 黑白反射屏。
- 输入：`KEY` + `BOOT_KEY`。
- UI：LVGL，1bit 原生设计，不依赖灰阶、渐变、阴影、半透明。
- AI：自研 Pixel Soul Cloud，固件端通过 `CustomCloudAIClient` 对接。
- MVP：`Home / Game / Info` 三主页面 + 全局 `AI Footer / ChatOverlay`。

## 固件交互基线

### BOOT_KEY

- 单击：下一页。页面循环：`Home -> Game -> Info -> Home`。
- 双击：返回 Home。
- 长按：打开 AI Footer，进入 `LISTENING...`，开始 AI 会话。

### 唤醒词

- 默认唤醒词：“你好，小智”。
- 检测到唤醒词后，行为等同于 `BOOT` 长按。
- 后续可配置为“你好，像素魂”。

### KEY

- Home：暂无操作。
- Game：单击得分，长按连击/连续得分。
- Info：暂无操作。
- AI Footer：暂无操作，后续可扩展为打断/清空。

## 强制架构约束

1. 页面只允许通过 `PageManager` 切换。
2. AI 会话只允许通过 `ChatOverlayController` / `AIService` 启动。
3. 按键底层必须使用 `espressif/button` 组件，项目层封装为 `ButtonService`。
4. Button 回调中禁止直接操作 LVGL、页面对象、音频、网络。
5. Button 回调只允许投递 AppEvent。
6. LVGL API 只允许在 LVGL/UI Task 中调用。
7. AI 后端必须通过 `AIClient` 抽象，固件 mock 阶段使用 `MockAIClient`，云端联调阶段使用 `CustomCloudAIClient`。
8. 音频播放、录音、TTS、提示音必须通过 `AudioService` 统一管理。
9. 唤醒词检测必须通过 `WakeWordService` 统一管理，不得绕过 AudioService 直接抢占麦克风。
10. 页面不得直接访问底层驱动。
11. 不得使用整屏复杂 bitmap 作为 UI 主体。
12. Footer 长文本滚动不强制实现，允许先截断或分段轮播。

## 代码开发风格

本项目按个人开发者长期维护优化，优先选择简洁、直接、低嵌套的实现。

- 优先标准库，非必要不新增依赖。
- 优先 dataclass / Enum / 小函数，避免复杂类层级。
- 函数只做一件事，命名表达意图。
- 使用 early return 减少嵌套。
- 不为假设中的未来需求预留抽象层。
- 不写大型状态机；必要状态用清晰 enum 和小型纯函数表达。
- 错误处理只覆盖真实边界：用户输入、外部输入、空值、非法状态、网络/文件/模型调用。
- 测试按行为场景命名，少 mock 内部实现，多验证输入输出和边界行为。
- 注释只解释不明显的设计约束或取舍，不复述代码做了什么。
- 单个文件保持短小；如果一个模块开始承担两个职责，优先拆成两个小模块。
- 避免深层嵌套、过长函数、过度泛型、复杂装饰器、动态元编程。

## Cloud / cloud_new 开发边界

- 旧 `cloud/` 目录保留为既有实现、文档和历史参考。
- 新开发优先看 `cloud_new/`，尤其是 `cloud_new/clients/*` 与后续 `cloud_new/session/*`。
- ASR/TTS/Agent provider client 只负责 provider 调用，不感知 WebSocket、设备状态、PCM 下发协议。
- Session / VoicePipeline 负责设备会话、状态流转、ASR -> Agent -> TTS 编排。
- Agent/Hermes backend 负责长期记忆和 Agent 语义上下文；项目侧 client 不实现长期记忆。
- `agent_session_key = sha256(device_id + ":" + active_session_id)`，仅内部使用，不下发给设备。
- 主链路不再引入 `user_id`、`guest_user_id`、`profile_id`。

## 推荐工程模块

```text
firmware/
  main/
  components/
    app_common/
    app_service/
    app_ui/
    display/
```

## Legacy P0 目标（历史参考）

P0 阶段曾以 mock 为主：三主页面、BOOT 翻页/回 Home/打开 AI Footer、AI Footer 模拟状态、Game 页 KEY 得分、1bit UI 清晰可读。当前新开发不要被 P0 mock 范围限制。

## 禁止事项

- 禁止把 Chat 重新实现为独立页面，除非先更新 PRD 和 Decisions。
- 禁止新增 `APP_PAGE_CHAT` 或任何有效独立 Chat 页面切换逻辑。
- 禁止在 ESP32 固件中明文保存第三方 AI API Key。
- 禁止为了视觉效果引入灰阶、渐变、阴影、复杂抗锯齿依赖。
- 禁止绕过 `AIClient` / `AudioService` / `WakeWordService` 等核心抽象直接调用底层实现。

## 测试与运行

Cloud 相关测试和 runtime 默认在 WSL 环境运行。

旧 `cloud/` 测试：

```bash
python3 -m unittest discover -s cloud/tests
```

`cloud_new` 测试优先按子目录运行 unit/mock 测试，避免默认触发真实模型或外部服务：

```bash
python3 -m unittest discover -s cloud_new/tests/agent_client
python3 -m unittest discover -s cloud_new/tests/asr_client
python3 -m unittest discover -s cloud_new/tests/tts_client
python3 -m unittest discover -s cloud_new/tests/session
```

如果某个测试需要真实模型、Hermes、GPT-SoVITS 或第三方 API，必须用环境变量显式开启，不得作为默认单元测试依赖。

## 文档维护规则

- 完成记录、验证记录和每日记录只能写入 `docs/PROGRESS.md`。
- `docs/pixel_soul_v05_compact_kanban.html` 只作为任务清单模板，不作为进度归档。
- `README.md` 只保留项目概况、快速开始、当前版本入口和文档索引。
- `CHANGELOG.md` 只记录版本级变更，不记录每日流水、构建流水或实机验证流水。
- `docs/ACCEPTANCE.md` 只记录验收标准，不记录当前完成状态。
- 专项文档不得新增短期计划、任务排期、每日完成流水或临时状态流水。
