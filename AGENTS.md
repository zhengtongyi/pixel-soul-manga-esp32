# AGENTS.md

请始终使用中文进行思考和回复。本文件面向 Codex、AI 编码助手与后续开发工程师。。开发时必须优先读取：

1. `docs/PRD.md`
2. `docs/TECHNICAL_DESIGN.md`
3. `docs/UI_SPEC.md`
4. `docs/ACCEPTANCE.md`
5. `cloud/docs/CLOUD_PROTOCOL.md`

## 项目上下文

Pixel Soul Manga 是一个 ESP32-S3 桌面 AI 宠物终端：

- 屏幕：400×300 横屏，1bit 黑白反射屏。
- 输入：`KEY` + `BOOT_KEY`。
- UI：LVGL，1bit 原生设计，不依赖灰阶、渐变、阴影、半透明。
- AI：自研 Pixel Soul Cloud，固件端通过 `CustomCloudAIClient` 对接。
- MVP：`Home / Game / Info` 三主页面 + 全局 `AI Footer / ChatOverlay`。

## 当前交互基线 v0.5

### BOOT_KEY

- 单击：下一页。页面循环：`Home -> Game -> Info -> Home`。
- 双击：返回 Home。
- 长按：打开 AI Footer，进入 `LISTENING...`，开始 AI 会话。

### 唤醒词

- 默认唤醒词：“你好，小智”。
- 检测到唤醒词后，行为等同于 `BOOT` 长按。
- 后续可配置为“你好，像素魂”。

### KEY

- Home：P0 暂无操作。
- Game：单击得分，长按连击/连续得分。
- Info：P0 暂无操作。
- AI Footer：P0 暂无操作，后续可扩展为打断/清空。

## 强制架构约束

1. 页面只允许通过 `PageManager` 切换。
2. AI 会话只允许通过 `ChatOverlayController` / `AIService` 启动。
3. 按键底层必须使用 `espressif/button` 组件，项目层封装为 `ButtonService`。
4. Button 回调中禁止直接操作 LVGL、页面对象、音频、网络。
5. Button 回调只允许投递 AppEvent。
6. LVGL API 只允许在 LVGL/UI Task 中调用。
7. AI 后端必须通过 `AIClient` 抽象，P0 使用 `MockAIClient`，P3 使用 `CustomCloudAIClient`。
8. 音频播放、录音、TTS、提示音必须通过 `AudioService` 统一管理。
9. 唤醒词检测必须通过 `WakeWordService` 统一管理，不得绕过 AudioService 直接抢占麦克风。
10. 页面不得直接访问底层驱动。
11. 不得使用整屏复杂 bitmap 作为 UI 主体。
12. Footer 长文本滚动 P0 不强制实现，允许先截断或分段轮播。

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

## P0 开发目标

P0 不接真实云端、不做真实唤醒词、不做完整音频流。P0 只要求：

- 三主页面可显示。
- BOOT 单击可翻页。
- BOOT 双击可回 Home。
- BOOT 长按可打开 AI Footer。
- AI Footer 可模拟 `LISTENING -> THINKING -> SPEAKING -> RESULT`。
- Game 页 KEY 单击得分。
- UI 在 1bit 屏上清晰可读。

## 禁止事项

- 禁止把 Chat 重新实现为独立页面，除非先更新 PRD 和 Decisions。
- 禁止新增 `APP_PAGE_CHAT` 或任何有效独立 Chat 页面切换逻辑。
- 禁止在 ESP32 固件中明文保存第三方 AI API Key。
- 禁止 P0 阶段直接实现复杂流式 ASR/LLM/TTS。
- 禁止为了视觉效果引入灰阶、渐变、阴影、复杂抗锯齿依赖。

## Cloud 客户端

Cloud 端 TTS/ASR/Agent 客户端代码在 `cloud/` 目录。关键文档与 Skill：

- MCP TTS 接入模式：`cloud/MCP_INTEGRATION.md`
- Cookie 登录态提取：`cloud/COOKIE_SKILL.md`（遇到 401/403 时加载）
- 测试在 `cloud/tests/`，统一在 WSL `Ubuntu-24.04-PIXEL` 运行。
- Codex 工具默认沙箱用户可能看不到用户已注册的 WSL distro；运行 WSL 测试时必须使用宿主授权/提权方式执行 `wsl -d Ubuntu-24.04-PIXEL`，不要用普通沙箱命令反复判断 distro 不存在。
- 标准测试命令：
  ```bash
  wsl -d Ubuntu-24.04-PIXEL -- bash -lc 'cd /mnt/d/Tools/ESP-IDF/projects/pixel-soul-manga-esp32 && python3 -m unittest discover -s cloud/tests'
  ```

## 文档维护规则

- 完成记录、验证记录和每日记录只能写入 `docs/PROGRESS.md`。
- `docs/pixel_soul_v05_compact_kanban.html` 只作为任务清单模板，不作为进度归档。
- `README.md` 只保留项目概况、快速开始、当前版本入口和文档索引。
- `CHANGELOG.md` 只记录版本级变更，不记录每日流水、构建流水或实机验证流水。
- `docs/ACCEPTANCE.md` 只记录验收标准，不记录当前完成状态。
- 专项文档不得新增短期计划、任务排期、每日完成流水或临时状态流水。
