# AGENTS.md

本文件面向 Codex、AI 编码助手和后续开发工程师，定义 Pixel Soul Manga 项目的强约束开发规则。

## 1. 项目上下文

Pixel Soul Manga 是一个 ESP32-S3 端云协同桌面 AI 宠物项目：

- 设备端：ESP-IDF、FreeRTOS、LVGL、400×300 横屏 1bit RLCD、KEY + BOOT_KEY、多外设、音频和 UI。
- 云端：自研 Pixel Soul Cloud，负责 ASR、LLM、TTS、会话管理、设备认证和角色人格。
- 目标：形成可演示、可维护、可写入简历的嵌入式 + 云端 AI 项目。

开发前必须阅读：

- `docs/PRD.md`
- `docs/TECHNICAL_DESIGN.md`
- `docs/CLOUD_ARCHITECTURE.md`
- `docs/CLOUD_PROTOCOL.md`
- `docs/UI_SPEC.md`
- `docs/ACCEPTANCE.md`

## 2. MVP 边界

P0 阶段只实现设备端产品壳闭环：

- DisplayService
- ButtonService using `espressif/button`
- EventBus
- PageManager
- Home / Chat / Game / Info 静态或半动态页面
- MockAIClient

P0 不实现真实云端 AI、完整 SoftAP 配网、流式音频、OTA、复杂 Settings、角色养成系统和整屏复杂图片 UI。

## 3. 架构规则

必须遵守依赖方向：

```text
Page -> Controller -> Service -> Driver
```

禁止：

- Page 直接访问底层 Driver。
- Button 回调直接操作 LVGL。
- esp_timer 回调直接操作 LVGL。
- Wi-Fi 回调直接操作页面。
- Controller 直接操作 codec、mic、speaker。
- ChatPage 直接访问 WebSocket 或云端 API。

## 4. 事件规则

所有外部输入都必须转换为 AppEvent：按键、传感器、RTC、Wi-Fi、AI、音频、游戏操作均进入 EventBus。页面只响应事件和状态，不直接轮询硬件。

## 5. UI 规则

- 屏幕固定为 400×300 横屏。
- 仅使用 1bit 黑白视觉。
- 禁止依赖灰阶、渐变、透明、阴影、抗锯齿细节。
- 中文正文最小字号 16px。
- 普通边框 2px，重点边框 3px。
- 每页最多一个主要插画元素。
- 角色 sprite 建议 64×64 或 96×96。
- 动画帧数建议 2-4 帧。
- 不使用整屏复杂 bitmap 作为 UI 主体。

## 6. 按键规则

底层采用 `espressif/button`。项目层封装 `ButtonService`。

| 按键 | 操作 | AppEvent | 行为 |
|---|---|---|---|
| KEY | 短按 | `APP_EVENT_KEY_SHORT` | 当前页面主操作 |
| KEY | 长按 | `APP_EVENT_KEY_LONG` | 当前页面增强操作 |
| BOOT | 短按 | `APP_EVENT_BOOT_BACK` | 返回上一级 |
| BOOT | 长按 | `APP_EVENT_BOOT_CHAT` | 进入 Chat |
| BOOT | 双击 | `APP_EVENT_BOOT_HOME` | 返回 Home |

Button 回调中只允许投递 AppEvent。

## 7. AI 规则

真实 AI 后端为自研 Pixel Soul Cloud，不接入小智作为目标后端。

设备端必须使用：

```text
AIService -> AIClient -> MockAIClient / CustomCloudAIClient
```

P0 使用 `MockAIClient`。P3 使用 `CustomCloudAIClient` 对接 Pixel Soul Cloud。ChatController 和 ChatPage 不允许感知具体 AI 后端。

## 8. 云端规则

云端采用分阶段实现：

- Cloud P0：Mock WebSocket Server。
- Cloud P1：文本 LLM。
- Cloud P2：非流式语音 ASR + LLM + TTS。
- Cloud P3：流式语音。

第三方 AI API Key 禁止写入 ESP32 固件，必须保存在云端。

## 9. 提交规则

每次新增功能必须检查：是否符合 PRD、UI_SPEC、是否绕过 PageManager / EventBus / Service 层、是否需要更新验收标准或风险登记表、是否扩大 MVP 范围。
