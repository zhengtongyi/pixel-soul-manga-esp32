# Pixel Soul Manga MVP PRD v0.6-showcase

## 1. 文档信息

| 项目 | 内容 |
|---|---|
| 产品名称 | Pixel Soul Manga |
| 文档版本 | v0.6-showcase |
| 硬件平台 | ESP32-S3-RLCD-4.2 |
| 屏幕规格 | 400×300 横屏，1bit 黑白显示 |
| 输入方式 | KEY + BOOT_KEY + 唤醒词 |
| AI 方案 | 自研 Pixel Soul Cloud |
| 状态 | Showcase Baseline |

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
| 单击 | 下一页 | 下一页，保留 AI Footer |
| 双击 | 返回 Home | 返回 Home，保留 AI Footer |
| 长按 | 打开 AI Footer，进入 AI 会话 | 退出 AI，会话收口并回默认 Footer |

默认页面循环：

```text
Home -> Game -> Info -> Home
```

### 4.2 唤醒词

默认唤醒词：

```text
你好，小智
```

AI 未激活时，唤醒词触发后行为等同于 BOOT 长按激活：

```text
Wake Word Detected -> AI Footer Open -> LISTENING...
```

后续版本可将唤醒词配置为“你好，像素魂”。

### 4.3 KEY

| 页面/状态 | KEY 单击 | KEY 长按 |
|---|---|---|
| Home | P0 暂无 | P0 暂无 |
| Game | 得分 +1 | 连击 / 连续得分 |
| Info | P0 暂无 | 长按 3 秒重置 Wi-Fi 并进入配网 |
| AI Footer | P0 暂无 | P0 暂无 |

## 5. AI Footer 需求

AI Footer 是底部交互栏的特殊模式。正常情况下 Footer 显示操作提示；进入 AI 会话后 Footer 切换为 AI 状态展示区域。

### 5.1 AI Footer 状态

| 状态 | 显示内容 |
|---|---|
| Idle | 非 active 时显示默认 Footer；active 初始态显示 AI 对话框 |
| Listening | `LISTENING...` |
| Thinking | `THINKING...` |
| Speaking | AI 回复文本 |
| Error | `AI ERROR` / `NET ERROR` |

AI 生命周期状态只保留 `IDLE / LISTENING / THINKING / SPEAKING`。音频上传和等待云端处理统一归入 `THINKING`，不单独显示 `UPLOADING...`。

### 5.2 AI 会话流程

```text
BOOT 长按 / 唤醒词
  -> AI Footer 显示 LISTENING...
  -> 设备持续感知用户语音输入
  -> 用户开始说话后采集本轮语音
  -> 用户说完后结束本轮采集
  -> 上传语音到 Pixel Soul Cloud
  -> Footer 显示 THINKING...
  -> 云端返回 text + audio
  -> Footer 显示 AI 回复文本
  -> AudioService 播放 TTS
  -> 用户可继续说话、打断、取消或等待自动收起
```

### 5.3 长文本显示策略

Footer 宽度有限，AI 回复必须使用短文本优先策略。

| 阶段 | 策略 |
|---|---|
| P0 | 超长文本截断 |
| P1 | 分段轮播 |
| P2 | 水平滚动 |
| P3 | 根据性能保留滚动或轮播 |

云端返回单一文本字段：

```json
{
  "text": "适合底部显示和语音播报的回复文本"
}
```

推荐限制：

- `text`：不超过 100 个中文字符。

设备侧不区分 `display_text / speak_text`，Footer 直接显示云端返回的 `text`。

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
- Mic 状态
- SD Card 状态
- Time 状态
- Footer 操作提示或 AI Footer

交互：

- BOOT 单击：进入 Home。
- BOOT 双击：返回 Home。
- BOOT 长按：打开 AI Footer。
- 唤醒词：打开 AI Footer。
- KEY 长按 3 秒：重置 Wi-Fi 并进入配网。

## 7. MVP 范围

### 7.1 P0 必须包含

- 三主页面：Home、Game、Info。
- BOOT 单击翻页。
- BOOT 双击返回 Home。
- BOOT 长按打开或退出 AI Footer。
- 唤醒词、AFE 音频流、云端 endpointing、云端会话和 TTS 播放闭环。
- 多轮对话、播放期打断、主动退出、超时降级和 `AI BUSY` 恢复。
- Game 页 KEY 单击得分。
- 1bit UI 清晰可读。

### 7.2 P0 不包含

- Footer 平滑滚动。
- 完整 Settings。
- 长聊天记录。
- 量产级远场唤醒调参。
- 设备侧多 provider 配置系统。

## 8. 阶段规划

| 阶段 | 目标 |
|---|---|
| P0 | 固件产品壳闭环，AI Footer 入口和三主页面 |
| P1 | RTC / SHTC3 / SdService / Info 状态，音频输入输出链路 |
| P2 | WakeNet / AFE stream / AudioService / AIService 接入 |
| P3 | 自研云端 AI 16000Hz PCM 多轮对话 |
| v0.6-showcase | 端云拆仓、关键 AI 场景验收、公开展示文档整理 |
