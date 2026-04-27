# Pixel Soul Manga

> 基于 ESP32-S3、400×300 横屏 1bit 黑白反射屏的漫画风桌面 AI 宠物终端。

Pixel Soul Manga 是一个面向个人开发求职作品的端云协同嵌入式项目。设备端负责 1bit UI、按键交互、外设驱动、音频输入输出与角色状态机；云端 Pixel Soul Cloud 负责设备会话、ASR、LLM、TTS、角色人格与后续记忆能力。

## 当前版本

| 项目    | 内容                    |
| ----- | --------------------- |
| 文档版本  | v0.4-cn               |
| 状态    | 中文架构基线                |
| 产品版本  | MVP v0.1              |
| 硬件平台  | ESP32-S3-RLCD-4.2 类设备 |
| 屏幕    | 400×300 横屏，1bit 黑白    |
| 输入    | KEY + BOOT_KEY        |
| AI 后端 | 自研 Pixel Soul Cloud   |

## MVP 页面

1. **Home**：常驻主页面，展示角色、时间、日期、温湿度和状态。
2. **Chat**：AI 对话页面，展示 Listening / Thinking / Speaking 状态。
3. **Game**：赛博木鱼小游戏，验证按键、动画、音效和计分逻辑。
4. **Info**：设备状态页，展示 Wi-Fi、AI、SD、Mic、Sensor、Battery 等状态。

## 全局按键规则

| 按键       | 操作  | 全局含义     |
| -------- | --- | -------- |
| KEY      | 短按  | 当前页面主操作  |
| KEY      | 长按  | 当前页面增强操作 |
| BOOT_KEY | 短按  | 返回上一级    |
| BOOT_KEY | 长按  | 进入 Chat  |
| BOOT_KEY | 双击  | 返回 Home  |

## 文档入口

| 文档                           | 说明                         |
| ---------------------------- | -------------------------- |
| `docs/PRD.md`                | 产品需求文档                     |
| `docs/TECHNICAL_DESIGN.md`   | 设备端全局技术架构                  |
| `docs/CLOUD_ARCHITECTURE.md` | 自研云端架构                     |
| `docs/CLOUD_PROTOCOL.md`     | ESP32 与云端 WebSocket 协议     |
| `docs/CLOUD_API.md`          | 云端 HTTP / WebSocket API 草案 |
| `docs/UI_SPEC.md`            | 1bit UI 设计规范               |
| `docs/ACCEPTANCE.md`         | 验收标准                       |
| `docs/RISK_REGISTER.md`      | 风险登记表                      |
| `docs/DECISIONS.md`          | 架构决策记录                     |
| `AGENTS.md`                  | 给 Codex / 开发工程师的实施约束       |

## 推荐开发顺序

1. P0：固件产品壳闭环：DisplayService、ButtonService、EventBus、PageManager、MockAIClient。
2. Cloud P0：云端 Mock WebSocket Server，验证端云协议和 Chat 状态流。
3. P1：接入 RTC、SHTC3、Wi-Fi 状态、Info 真实状态。
4. P2：接入 SD、WAV、ES8311、ES7210，完成音频基础链路。
5. P3：接入 Pixel Soul Cloud 真实 ASR / LLM / TTS。

## 关键约束

- UI 必须按 1bit 黑白屏设计，不依赖灰阶、渐变、透明、阴影。
- 页面切换必须通过 `PageManager`。
- 按键事件必须通过 `ButtonService` 投递到 `EventBus`。
- 音频必须统一通过 `AudioService`。
- AI 必须通过 `AIService` 和 `AIClient` 抽象，不允许页面直接调用云端。
- P0 阶段必须使用 `MockAIClient` 跑通产品闭环，真实云端 AI 不阻塞 P0。

## Current Status

### Day 2 Completed

The project has completed the product app shell baseline.

Implemented:

- ESP-IDF project structure
- LVGL/RLCD display initialization
- KEY / BOOT_KEY input service
- AppEvent bus
- Page manager
- Home / Chat / Game / Info skeleton pages
- Persistent UI shell with status bar, content area, and footer bar

Next:

- Day 3: implement 1-bit static UI layout for all MVP pages.
