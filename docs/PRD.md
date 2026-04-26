# Pixel Soul Manga MVP 产品需求文档

| 字段 | 内容 |
|---|---|
| 文档版本 | v0.4-cn |
| 状态 | MVP 基线，已中文化 |
| 产品版本 | MVP v0.1 |
| 硬件 | ESP32-S3-RLCD-4.2 类设备 |
| 屏幕 | 400×300 横屏，1bit 黑白 |
| 输入 | KEY + BOOT_KEY |
| AI 后端 | 自研 Pixel Soul Cloud |

## 1. 产品定位

Pixel Soul Manga 是一款基于 ESP32-S3 的 1bit 黑白漫画风桌面 AI 宠物终端。它不是普通信息屏，也不是单纯语音音箱，而是通过像素角色、漫画气泡、环境感知、实体按键和 AI 对话，形成一个具备陪伴感和可演示性的嵌入式 AI 产品。

项目面向个人开发求职展示，目标是体现嵌入式多外设整合、1bit UI 设计、双按键交互、端云协同 AI 架构、需求文档和验收管理能力。

## 2. 产品目标

### 用户目标

- 用户可以将设备放在桌面，快速查看时间、日期、温湿度和设备状态。
- 用户可以通过长按 BOOT_KEY 快速进入 AI 对话。
- 用户可以通过 KEY 与角色和小游戏进行轻量互动。
- 用户可以通过 Info 页面查看 Wi-Fi、AI、SD、Mic、Sensor、Battery 等状态。

### 项目目标

- 建立完整的 ESP32-S3 端侧产品壳。
- 建立稳定的 PageManager、EventBus、ButtonService 架构。
- 在 P0 使用 MockAIClient 完成 Chat 页面闭环。
- 在 P3 接入自研 Pixel Soul Cloud 完成真实 AI 对话。
- 形成可展示、可复现、可维护的 GitHub 求职项目。

## 3. MVP 范围

### MVP 包含

| 模块 | 内容 |
|---|---|
| 页面 | Home / Chat / Game / Info |
| 输入 | KEY 短按/长按，BOOT 短按/长按/双击 |
| UI | 400×300 横屏 1bit 黑白 UI |
| Home | 时间、日期、温湿度、角色、状态栏 |
| Chat | Listening / Thinking / Speaking / Error 状态 |
| Game | 赛博木鱼：敲击、功德 +1、连击、得分 |
| Info | Wi-Fi、AI、SD、Mic、Sensor、Battery 状态 |
| AI | P0 MockAIClient，P3 CustomCloudAIClient |
| 云端 | Pixel Soul Cloud 分阶段实现 |

### MVP 不包含

- 设备端复杂 Settings。
- 设备端输入 Wi-Fi 密码。
- 复杂多轮聊天记录。
- 角色养成系统。
- 多角色商店。
- OTA。
- 流式语音对话作为 P0 目标。
- 复杂灰阶漫画背景。
- 整屏复杂图片 UI。

## 4. 页面需求

### Home 页面

目标：作为常驻主页面，展示角色、时间、日期、温湿度和基础设备状态。

展示内容：顶部状态栏、左侧角色区域、右侧日期/时间/温湿度卡片、底部操作栏。

| 操作 | 行为 |
|---|---|
| KEY 短按 | 切换到 Game |
| KEY 长按 | 触发角色互动 |
| BOOT 短按 | 提示“已在主页”或无动作 |
| BOOT 长按 | 进入 Chat |
| BOOT 双击 | 保持 Home |

### Chat 页面

目标：承载 AI 对话流程，展示用户问题、AI 回复和当前 AI 状态。

状态：IDLE、LISTENING、THINKING、SPEAKING、ERROR。

| 操作 | 行为 |
|---|---|
| KEY 短按 | 继续下一轮 / 打断播报 |
| KEY 长按 | 清空当前对话显示 |
| BOOT 短按 | 返回来源页 |
| BOOT 长按 | 重新监听 |
| BOOT 双击 | 返回 Home |

### Game 页面

目标：提供轻量娱乐互动，验证按键、音效、动画和状态更新能力。

| 操作 | 行为 |
|---|---|
| KEY 短按 | 敲击 |
| KEY 长按 | 重置本轮 |
| BOOT 短按 | 返回上一级 |
| BOOT 长按 | 进入 Chat |
| BOOT 双击 | 返回 Home |

### Info 页面

目标：展示设备运行状态，用于用户查看和开发调试。

展示内容：Wi-Fi、IP、AI、SD、Mic、Sensor、Battery。

| 操作 | 行为 |
|---|---|
| KEY 短按 | 切换信息分组 |
| KEY 长按 | 刷新 / 自检 |
| BOOT 短按 | 返回上一级 |
| BOOT 长按 | 进入 Chat |
| BOOT 双击 | 返回 Home |

## 5. 全局按键规则

| 按键 | 操作 | 全局含义 |
|---|---|---|
| KEY | 短按 | 当前页面主操作 |
| KEY | 长按 | 当前页面增强操作 |
| BOOT_KEY | 短按 | 返回上一级 |
| BOOT_KEY | 长按 | 进入 Chat |
| BOOT_KEY | 双击 | 返回 Home |

## 6. 云端 AI 范围

项目不以小智作为目标 AI 后端。真实 AI 接入目标为自研 Pixel Soul Cloud。

| 阶段 | 内容 |
|---|---|
| P0 | 设备端 MockAIClient，无真实云端依赖 |
| Cloud P0 | Mock WebSocket Server，返回固定状态和文本 |
| Cloud P1 | 文本 LLM 对话 |
| Cloud P2 | 非流式 ASR + LLM + TTS |
| Cloud P3 | 流式语音对话 |

ESP32 固件不得保存第三方 AI API Key。

## 7. 异常状态

| 异常 | 页面表现 | 系统行为 |
|---|---|---|
| Wi-Fi 未连接 | Wi-Fi Offline | Chat 显示网络不可用 |
| AI 离线 | AI Offline | Chat 进入 ERROR |
| SD 缺失 | SD Error | 使用内置默认资源 |
| 传感器失败 | 温湿度显示 `--` | 角色进入错误或困惑状态 |
| 语音失败 | 没听清 / Error | 可重新监听 |
| 云端超时 | Timeout | 可 BOOT 返回 Home |

## 8. 验收概览

MVP P0 通过标准：设备启动进入 Home；KEY 可循环 Home → Game → Info → Home；任意页面 BOOT 长按进入 Chat；Chat 中 BOOT 短按返回来源页；任意页面 BOOT 双击返回 Home；Chat Mock 能显示 Listening / Thinking / Speaking；1bit UI 在实机可读；不依赖真实云端即可演示产品主流程。
