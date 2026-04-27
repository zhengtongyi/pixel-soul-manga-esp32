# Pixel Soul Manga MVP PRD v0.5-interaction

## 1. 文档信息

| 项目 | 内容 |
|---|---|
| 产品名称 | Pixel Soul Manga |
| 文档版本 | v0.5-interaction |
| 硬件平台 | ESP32-S3-RLCD-4.2 |
| 屏幕规格 | 400×300 横屏，1bit 黑白显示 |
| 输入方式 | KEY + BOOT_KEY + 唤醒词 |
| AI 方案 | 自研 Pixel Soul Cloud |
| 状态 | Interaction Baseline |

## 2. 产品定位

Pixel Soul Manga 是一款基于 ESP32-S3 的 1bit 黑白漫画风桌面 AI 宠物终端。它通过像素角色、底部 AI Footer、环境信息、小游戏和自研云端 AI，提供一个适合桌面常驻的轻量陪伴型交互设备。

本版本将 AI 对话从独立 Chat 页面调整为全局底部 ChatOverlay，使用户在 Home、Game、Info 任意页面都可以通过 BOOT 长按或唤醒词进入 AI 会话。

## 3. MVP 页面结构

MVP 页面结构为：

```text
Home
Game
Info
+ 全局 AI Footer / ChatOverlay
```

不再将 Chat 作为独立页面。

## 4. 核心交互

### 4.1 BOOT_KEY

| 操作 | 默认状态行为 | AI Footer 激活时行为 |
|---|---|---|
| 单击 | 下一页 | 关闭 / 取消 AI Footer |
| 双击 | 返回 Home | 停止 AI 会话并返回 Home |
| 长按 | 打开 AI Footer，进入 LISTENING | 重新开始 LISTENING |

默认页面循环：

```text
Home -> Game -> Info -> Home
```

### 4.2 唤醒词

默认唤醒词：

```text
你好，小智
```

唤醒词触发后行为等同于 BOOT 长按：

```text
Wake Word Detected -> AI Footer Open -> LISTENING...
```

后续版本可将唤醒词配置为“你好，像素魂”。

### 4.3 KEY

| 页面/状态 | KEY 单击 | KEY 长按 |
|---|---|---|
| Home | P0 暂无 | P0 暂无 |
| Game | 得分 +1 | 连击 / 连续得分 |
| Info | P0 暂无 | P0 暂无 |
| AI Footer | P0 暂无 | P0 暂无 |

## 5. AI Footer 需求

AI Footer 是底部交互栏的特殊模式。正常情况下 Footer 显示操作提示；进入 AI 会话后 Footer 切换为 AI 状态展示区域。

### 5.1 AI Footer 状态

| 状态 | 显示内容 |
|---|---|
| Listening | `LISTENING...` |
| Uploading | `UPLOADING...` |
| Thinking | `THINKING...` |
| Speaking | `SPEAKING...` 或 AI 回复文本 |
| Result | `AI: <display_text>` |
| Error | `AI ERROR` / `NET ERROR` |

### 5.2 AI 会话流程

```text
BOOT 长按 / 唤醒词
  -> AI Footer 显示 LISTENING...
  -> AudioService 开始采集音频
  -> 用户说完
  -> 上传音频到 Pixel Soul Cloud
  -> Footer 显示 THINKING...
  -> 云端返回 display_text / speak_text / audio
  -> Footer 显示 AI 回复文本
  -> AudioService 播放 TTS
  -> 结束后保持结果或自动收起
```

### 5.3 长文本显示策略

Footer 宽度有限，AI 回复必须使用短文本优先策略。

| 阶段 | 策略 |
|---|---|
| P0 | 超长文本截断 |
| P1 | 分段轮播 |
| P2 | 水平滚动 |
| P3 | 根据性能保留滚动或轮播 |

云端应返回两个字段：

```json
{
  "display_text": "适合底部显示的短文本",
  "speak_text": "适合语音播报的完整文本"
}
```

推荐限制：

- `display_text`：不超过 40 个中文字符。
- `speak_text`：不超过 100 个中文字符。

## 6. 页面需求

### 6.1 Home

目标：作为桌面常驻页，展示时间、日期、温湿度、角色状态。

展示内容：

- 当前时间
- 日期
- Wi-Fi 图标
- 电池图标
- 角色
- 角色气泡
- 温度
- 湿度
- 默认 Footer 操作提示

交互：

- BOOT 单击：进入 Game。
- BOOT 双击：返回 / 保持 Home。
- BOOT 长按：打开 AI Footer。
- 唤醒词：打开 AI Footer。
- KEY：P0 暂无。

### 6.2 Game

目标：提供轻量按键互动，验证按键、音效、角色反馈和得分逻辑。

展示内容：

- 木鱼 / 得分主题图形
- 角色庆祝状态
- 当前得分
- 连击数
- Footer 操作提示或 AI Footer

交互：

- KEY 单击：得分 +1。
- KEY 长按：连击 / 连续得分。
- BOOT 单击：进入 Info。
- BOOT 双击：返回 Home。
- BOOT 长按：打开 AI Footer。
- 唤醒词：打开 AI Footer。

### 6.3 Info

目标：展示设备状态，用于用户查看与开发调试。

展示内容：

- Wi-Fi 状态
- IP 地址
- AI 状态
- SD 卡状态
- Mic 状态
- Sensor 状态
- Battery 状态
- Footer 操作提示或 AI Footer

交互：

- BOOT 单击：进入 Home。
- BOOT 双击：返回 Home。
- BOOT 长按：打开 AI Footer。
- 唤醒词：打开 AI Footer。
- KEY：P0 暂无。

## 7. MVP 范围

### 7.1 P0 必须包含

- 三主页面：Home、Game、Info。
- BOOT 单击翻页。
- BOOT 双击返回 Home。
- BOOT 长按打开 AI Footer。
- AI Footer Mock 状态流程。
- Game 页 KEY 单击得分。
- 1bit UI 清晰可读。

### 7.2 P0 不包含

- 真实唤醒词检测。
- 真实云端 AI。
- 真实音频流 ASR/LLM/TTS。
- Footer 平滑滚动。
- 完整 Settings。
- 长聊天记录。

## 8. 阶段规划

| 阶段 | 目标 |
|---|---|
| P0 | 固件产品壳闭环，AI Footer Mock |
| P1 | 真实 RTC / SHTC3 / Info 状态，Footer 分段轮播 |
| P2 | 音频播放、Mic RMS、WakeWordService、Footer 滚动 |
| P3 | 自研云端 AI 音频流对话 |

