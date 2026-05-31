# Pixel Soul Manga MVP PRD v0.7-device-baseline

## 1. 文档信息

| 项目 | 内容 |
|---|---|
| 产品名称 | Pixel Soul Manga |
| 文档版本 | v0.7-device-baseline |
| 硬件平台 | ESP32-S3-RLCD-4.2 |
| 屏幕规格 | 400×300 横屏，1bit 黑白显示 |
| 输入方式 | KEY + BOOT_KEY + 唤醒词基础链路 |
| AI 方案 | 云端 AI 服务独立仓库，设备侧默认固件接入 AI Session 编排 |
| 状态 | Device Baseline |

## 2. 产品定位

Pixel Soul Manga 是一款基于 ESP32-S3 的 1bit 黑白漫画风桌面 AI 宠物终端。当前设备侧版本聚焦页面、按键、环境信息、小游戏、音频、唤醒词、AFE 音频流和 WebSocket IO 基础链路。

云端 AI 服务已拆分到独立仓库。当前默认固件通过 AppSessionController 组合 `SRService`、`AudioService`、`WebSocketTask` 和 `Session`，设备侧仍不内置云端 Agent/ASR/TTS 实现。

## 3. MVP 页面结构

MVP 页面结构为：

```text
Home
Game
Info
+ FooterBar
```

不再将 Chat 作为独立页面。当前 FooterBar 只承担页面操作提示和短状态展示。

## 4. 核心交互

### 4.1 BOOT_KEY

| 操作 | 当前行为 |
|---|---|
| 单击 | 下一页 |
| 双击 | 返回 Home |
| 长按 | AI inactive 时启动 Session；AI active 时停止 Session |

默认页面循环：

```text
Home -> Game -> Info -> Home
```

### 4.2 唤醒词

默认唤醒词：

```text
你好，小智
```

当前 `SRService` 只输出 WakeNet 事件和 AFE 后 16kHz mono PCM stream，不直接启动云端会话。

后续版本可将唤醒词配置为“你好，像素魂”。

### 4.3 KEY

| 页面 | KEY 单击 | KEY 长按 |
|---|---|---|
| Home | P0 暂无 | P0 暂无 |
| Game | 得分 +1 | 连击 / 连续得分 |
| Info | P0 暂无 | 长按 3 秒重置 Wi-Fi 并进入配网 |

## 5. FooterBar 需求

FooterBar 是全局固定底栏，不归单个页面直接管理。当前默认固件中 FooterBar 显示页面操作提示。

| 页面 | 默认 Footer |
|---|---|
| Home | `BOOT 下一页` / `BOOT双击 HOME` |
| Game | `KEY 得分` / `KEY长按 连击` |
| Info | `KEY 长按3秒配网` |

Footer 长文本滚动不作为当前 P0 强制项；需要时允许先截断或分段轮播。

## 6. 页面需求

### 6.1 Home

目标：作为桌面常驻页，展示时间、日期、温湿度、角色状态。

展示内容：

- 当前时间
- 日期
- Wi-Fi 图标
- 角色
- 角色气泡
- 温度
- 湿度
- 默认 Footer 操作提示

交互：

- BOOT 单击：进入 Game。
- BOOT 双击：返回 / 保持 Home。
- BOOT 长按：AI inactive 时启动 Session；AI active 时停止 Session。
- KEY：P0 暂无。

### 6.2 Game

目标：提供轻量按键互动，验证按键、音效、角色反馈和得分逻辑。

展示内容：

- 木鱼 / 得分主题图形
- 角色庆祝状态
- 当前得分
- 连击数
- Footer 操作提示

交互：

- KEY 单击：得分 +1。
- KEY 长按：连击 / 连续得分。
- BOOT 单击：进入 Info。
- BOOT 双击：返回 Home。
- BOOT 长按：AI inactive 时启动 Session；AI active 时停止 Session。

### 6.3 Info

目标：展示设备状态，用于用户查看与开发调试。

展示内容：

- Wi-Fi 状态
- IP 地址
- AI 状态
- Mic 状态
- SD Card 状态
- Time 状态
- Footer 操作提示

AI 状态当前由网络状态推导：

| 条件 | 显示 |
|---|---|
| 网络已连接并有 IP | `Ready` |
| 正在或需要配网 | `Setup Wi-Fi` |
| 其他 | `Offline` |

交互：

- BOOT 单击：进入 Home。
- BOOT 双击：返回 Home。
- BOOT 长按：AI inactive 时启动 Session；AI active 时停止 Session。
- KEY 长按 3 秒：重置 Wi-Fi 并进入配网。

## 7. 设备侧基础链路

### 7.1 AudioService

`AudioService` 统一管理音频输入/输出 token，避免录音、播放、测试路径抢占 I2S/codec。

### 7.2 SRService

`SRService` 负责：

- 启动和停止 ESP-SR AFE。
- 获取 WakeNet 事件。
- 提供 AFE 后 16kHz mono PCM stream。

`SRService` 不负责创建云端会话、不操作 WebSocket、不判断 stop intent、不更新页面。

### 7.3 WebSocketTask

`WebSocketTask` 负责：

- WebSocket connect 后发送 JSON text frame。
- 接收 JSON text frame 并投递 `WEBSOCKET_RX_JSON`。
- recv timeout 不主动断开连接。
- connected 后默认从 ringbuf 尝试读取并发送 binary frame，ringbuf 为空时不发送。
- 接收 binary frame 后写入 audio rx ringbuf。
- remote close / local close 后回到 disconnected。
- oversized text frame 投递 `WEBSOCKET_RX_ERROR` 并断开。

`WebSocketTask` 不解析业务 JSON，不管理 session/turn 生命周期，不做自动重连，不更新 UI。

## 8. MVP 范围

### 8.1 P0 必须包含

- 三主页面：Home、Game、Info。
- BOOT 单击翻页。
- BOOT 双击返回 Home。
- BOOT 长按可启停 AI Session，且不改变当前主页面。
- Game 页 KEY 单击得分。
- Info 页 KEY 长按 3 秒进入配网维护入口。
- AudioService 输入/输出 token 链路。
- SRService WakeNet 事件和 AFE mono PCM stream。
- WebSocketTask text/binary/close/error 基础 IO pump。
- 1bit UI 清晰可读。

### 8.2 P0 不包含

- 云端 Agent/ASR/TTS 实现在设备仓库内置。
- Footer 平滑滚动。
- 完整 Settings。
- 长聊天记录。
- 量产级远场唤醒调参。
- 设备侧多 provider 配置系统。

## 9. 阶段规划

| 阶段 | 目标 |
|---|---|
| P0 | 固件产品壳闭环，三主页面和基础服务可运行 |
| P1 | RTC / SHTC3 / SdService / Info 状态，音频输入输出链路 |
| P2 | WakeNet / AFE stream / AudioService / WebSocketTask 基础链路 |
| P3 | 新增独立会话业务模块，组合 SR / Audio / WebSocketTask 对接云端协议 |
| v0.7-device-baseline | 端云拆仓后设备侧基础链路、文档和测试入口收敛 |
