# Pixel Soul Manga 验收标准

| 字段 | 内容 |
|---|---|
| 文档版本 | v0.4-cn |
| 范围 | MVP P0-P3 |

## 1. P0 产品壳验收

| 编号 | 标准 |
|---|---|
| AC-P0-001 | 设备启动后默认进入 Home 页面。 |
| AC-P0-002 | Home 页面在 1bit 屏上清晰可读。 |
| AC-P0-003 | KEY 短按可循环 Home → Game → Info → Home。 |
| AC-P0-004 | 任意页面 BOOT 长按进入 Chat。 |
| AC-P0-005 | Chat 页面 BOOT 短按返回来源页。 |
| AC-P0-006 | 任意页面 BOOT 双击返回 Home。 |
| AC-P0-007 | Chat 使用 MockAIClient 显示 LISTENING / THINKING / SPEAKING。 |
| AC-P0-008 | Button 回调不直接操作 LVGL。 |
| AC-P0-009 | 页面切换只通过 PageManager。 |
| AC-P0-010 | P0 不依赖真实云端即可完整演示主流程。 |

## 2. 按键验收

| 编号 | 标准 |
|---|---|
| AC-KEY-001 | KEY 短按触发 `APP_EVENT_KEY_SHORT`。 |
| AC-KEY-002 | KEY 长按触发 `APP_EVENT_KEY_LONG`。 |
| AC-KEY-003 | BOOT 短按触发 `APP_EVENT_BOOT_BACK`。 |
| AC-KEY-004 | BOOT 长按触发 `APP_EVENT_BOOT_CHAT`。 |
| AC-KEY-005 | BOOT 双击触发 `APP_EVENT_BOOT_HOME`。 |
| AC-KEY-006 | 长按不应误触发短按。 |
| AC-KEY-007 | 双击不应触发两次短按。 |

## 3. 页面验收

### Home

- 显示时间、日期、Wi-Fi、电池、温度、湿度和角色。
- 底部提示按键含义。
- 温湿度无数据时显示 `--`。

### Chat

- 显示用户气泡和 AI 气泡。
- 支持 LISTENING / THINKING / SPEAKING / ERROR。
- BOOT 短按返回来源页。
- 真实 AI 离线时不死机。

### Game

- KEY 敲击后分数增加。
- 页面显示功德 +1、连击、得分。
- BOOT 返回逻辑正常。

### Info

- 显示 Wi-Fi、IP、AI、SD、Mic、Sensor、Battery。
- 异常状态显示 Error / Offline / `--`。

## 4. 云端验收

### Cloud P0

| 编号 | 标准 |
|---|---|
| AC-CLOUD-P0-001 | WebSocket 服务可启动。 |
| AC-CLOUD-P0-002 | 设备发送 hello 后收到 hello_ack。 |
| AC-CLOUD-P0-003 | chat_start 后云端依次返回 listening、thinking、speaking。 |
| AC-CLOUD-P0-004 | 云端返回固定 user_text 和 ai_text。 |

### Cloud P1

- 云端支持文本输入。
- LLM 返回 display_text 和 speak_text。
- display_text 长度适合 1bit 屏。

### Cloud P2

- 设备上传音频后云端完成 ASR / LLM / TTS。
- 设备可播放云端返回音频。

## 5. 稳定性验收

| 编号 | 标准 |
|---|---|
| AC-SYS-001 | 连续运行 2 小时不崩溃。 |
| AC-SYS-002 | Wi-Fi 断开时页面仍可操作。 |
| AC-SYS-003 | SD 缺失时设备仍能进入 Home。 |
| AC-SYS-004 | AI 超时时可返回 Home。 |
| AC-SYS-005 | 页面切换响应时间小于 300ms。 |
