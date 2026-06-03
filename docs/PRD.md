# Pixel Soul Manga ESP32 PRD

## 产品定位

Pixel Soul Manga ESP32 是一款基于 ESP32-S3 的 1bit 黑白漫画风桌面 AI 宠物终端。设备侧聚焦稳定的实体交互、状态展示、音频输入输出、唤醒词、WebSocket IO 和 AI Session 设备状态机；云端 ASR、Agent、TTS 和 provider runtime 位于独立仓库。

## 硬件与输入

| 项目 | 内容 |
|---|---|
| 硬件平台 | ESP32-S3-RLCD-4.2 |
| 屏幕 | 400x300 横屏 1bit 黑白反射屏 |
| 输入 | `BOOT_KEY`、`KEY`、WakeNet 唤醒词 |
| 音频 | 麦克风输入、扬声器输出、16kHz mono PCM 上下行 |
| 传感器 | SHTC3 温湿度、PCF85063 RTC、SD 卡状态 |

## 页面结构

```text
Home
Game
Info
+ global FooterBar
```

不设置独立 Chat 页面。AI 状态和回复文本统一显示在全局 Footer。

## 按键语义

### BOOT_KEY

| 操作 | 行为 |
|---|---|
| 单击 | 下一页：`Home -> Game -> Info -> Home` |
| 双击 | 回 Home |
| 长按，AI inactive | 显示 `请说：你好，小智`，等待 WakeNet；此时不创建 Session |
| 长按，AI active/connecting | 停止当前 Session，Footer 回页面默认提示 |

### KEY

| 场景 | 行为 |
|---|---|
| AI `SPEAKING` | 单击优先本地停止当前 TTS 输出，发送 `turn_terminate(reason="key_click")`，回 `LISTENING` |
| Game 页 | 单击得分 +1，长按连续得分 |
| Info 页 | 超长按重置 Wi-Fi 凭据并进入配网 |
| 其他页面 | 当前忽略，保留给未来页面业务 |

## 唤醒与 AI 交互

默认唤醒词：

```text
你好，小智
```

业务链路：

```text
BOOT 长按
  -> Footer 显示 请说：你好，小智
  -> SRService 继续监听 WakeNet

WakeNet 命中
  -> AppAIRuntime 启动 Session
  -> session_start
  -> session_start_ack
  -> wake_start
  -> Session LISTENING
```

正式用户输入窗口打开后，设备侧 Voice Activity 决定何时发布 AFE 后 PCM。云端负责 ASR final、Agent、TTS、endpointing 和文本分类。

## Footer 需求

默认 Footer：

| 页面 | 内容 |
|---|---|
| Home | `BOOT 下一页` / `BOOT长按 AI` / `BOOT双击 HOME` |
| Game | `KEY 得分` / `KEY长按 连击` |
| Info | `KEY 长按3秒配网` |

AI Footer：

| 状态 | 显示 |
|---|---|
| Wake Prompt | `请说：你好，小智` |
| Cold Start | `WAIT SESSION` |
| Listening | `LISTENING...` |
| Thinking | `THINKING...` |
| Speaking | 云端 `output_text` |
| Error | `AI ERROR` 或具体错误提示 |

Footer 长文本使用水平循环滚动，不在 App 层截断协议内完整文本。

## 页面需求

### Home

目标：桌面常驻页，展示时间、日期、Wi-Fi 状态、角色、温湿度和 Footer。

### Game

目标：提供轻量按键互动，验证按键、音效、角色反馈和得分逻辑。

### Info

目标：展示设备状态，用于用户查看与开发调试。

展示项：

- Wi-Fi / IP
- AI 状态
- Mic / Audio 状态
- SD Card
- Time
- 温湿度相关状态

## 设备侧基础能力

| 能力 | 要求 |
|---|---|
| AudioService | 管理输入/输出 token，避免录音和播放互相抢占。 |
| SRService | 提供 WakeNet、Voice Activity 和 AFE mono PCM 发布，不创建云端会话。 |
| Session | 维护 AI Session、turn、output context 和上下行管道开关。 |
| Protocol | 构建和解析 `ai-session-ws/1` JSON 消息。 |
| WebSocketTask | 搬运 WebSocket text/binary frame，不解析业务 JSON。 |
| TTSPlayer | 播放云端下发的 PCM。 |
| NetworkService | Wi-Fi STA、AP 配网、凭据存储和网络 snapshot。 |
| Display | 1bit RLCD / LVGL 稳定刷新。 |

## 非目标

- 不在设备仓库内置 ASR、Agent、TTS provider。
- 不在设备保存第三方 API key。
- 不把 Chat 做成独立页面。
- 不在 WebSocketTask 中解析业务协议。
- 不由页面直接访问 SR、WebSocket、BSP 或 codec。
- 不把测试流水、串口日志、云端 record、模型和音频输出提交到仓库。

## 后续方向

- KEY 播放期打断已接入协议级 `turn_terminate`，用于通知云端取消当前 turn；本地停播不等待 ACK。
- 量产配置入口：云端地址、音量、唤醒词模型、调试开关。
- 远场唤醒、播放期回声和 Voice Activity 参数持续调优。
- Footer 和 1bit UI 进一步视觉打磨。
