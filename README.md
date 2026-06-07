# Pixel Soul Manga ESP32

[![Pixel Soul Manga ESP32 demo](docs/assets/demo-cover.jpg)](https://www.bilibili.com/video/BV1LdEs62EFB/)

Pixel Soul Manga ESP32 是一个运行在 ESP32-S3 上的 400x300 横屏 1bit 黑白反射屏桌面 AI 宠物终端。设备侧负责 UI、按键、传感器、音频采集/播放、唤醒词、AFE 音频流、WebSocket IO 和 AI Session 设备状态机；ASR、Agent、TTS 与 provider runtime 位于独立云端仓库。

演示视频：<https://www.bilibili.com/video/BV1LdEs62EFB/>

## 相关仓库

| 仓库 | 职责 | GitHub | Gitee |
| --- | --- | --- | --- |
| 设备固件 | ESP32-S3 固件、设备侧协议和设备侧文档 | [pixel-soul-manga-esp32](https://github.com/zhengtongyi/pixel-soul-manga-esp32) | [pixel-soul-manga-esp32](https://gitee.com/zhengtongyi/pixel-soul-manga-esp32) |
| 云端服务 | ASR、Agent、TTS 和 provider runtime | [pixel-soul-cloud-new](https://github.com/zhengtongyi/pixel-soul-cloud-new) | [pixel-soul-cloud-new](https://gitee.com/zhengtongyi/pixel-soul-cloud-new) |
| Pi Agent Gateway | Pi Agent gateway/provider 运行仓库 | [pixel-soul-pi-agent-gateway](https://github.com/zhengtongyi/pixel-soul-pi-agent-gateway) | [pixel-soul-pi-agent-gateway](https://gitee.com/zhengtongyi/pixel-soul-pi-agent-gateway) |

## Demo / Showcase

演示视频展示了设备端反射屏 UI、BOOT/KEY 按键交互、WakeNet 唤醒、云端 ASR/Agent/TTS 会话、TTS 播放和 KEY 播放期打断等主链路。视频由 B 站承载，仓库只保留封面图和演示链接，避免把大体积 mp4 测试产物提交进设备固件仓库。

## 当前能力

- `Home / Game / Info` 三主页面和全局 Footer。
- `BOOT_KEY` 单击翻页、双击回 Home、长按进入或退出 AI 交互入口。
- `KEY` 在 Game 页计分；AI 播放中单击会本地停止当前输出；Info 页超长按进入配网维护入口。
- Wi-Fi STA / AP 配网、RTC/SNTP、SHTC3 温湿度、SD 状态、音频输入输出资源管理。
- ESP-SR WakeNet + AFE mono PCM stream；设备侧 Voice Activity 只负责决定什么时候向云端发布用户语音。
- `ai-session-ws/1` 设备协议：`session_start -> wake_start -> binary PCM -> turn_new/output_text/binary PCM/turn_done -> session_close`。
- WebSocketTask 只做 text/binary frame IO pump，不解析业务 JSON。

## 快速开始

推荐环境：

```text
Windows 10/11
ESP-IDF v5.5.3
目标芯片 ESP32-S3
终端 ESP-IDF PowerShell
```

```powershell
. 'C:\Espressif\tools\Microsoft.v5.5.3.PowerShell_profile.ps1'
idf.py build
idf.py -p COMx flash monitor
```

`COMx` 替换为实际串口，例如 `COM6`。monitor 中使用 `Ctrl + ]` 退出。

本仓库不提供本地一键部署脚本；构建、烧录和串口监视由开发者在本机 ESP-IDF 环境中执行。

## 仓库边界

本仓库只提交 ESP32-S3 设备固件、设备侧协议和设备侧文档。

不提交：

- `managed_components/`：由 ESP-IDF Component Manager 根据 `main/idf_component.yml` 和 `dependencies.lock` 恢复。
- 本地 build、日志、模型、真实 `.env`、测试 record、个人音色样本。
- 云端 ASR/Agent/TTS/provider 实现。

## 目录结构

```text
main/                  ESP-IDF app_main 入口
components/
  app_application/     页面、Footer、按键语义和 AI Session 编排
  bsp/                 板级引脚、I2C、I2S、GPIO 初始化
  display/             RLCD / LVGL 显示适配
  service/             Button、Network、Audio、SR、Session、Protocol、WebSocketTask 等服务
  test/                ESP-IDF 设备侧测试入口
docs/                  产品、架构、协议、UI、模块和测试文档
tools/                 本地辅助工具
```

## 文档入口

- [文档导航](docs/README.md)
- [快速开始](docs/GETTING_STARTED.md)
- [产品 PRD](docs/PRD.md)
- [系统架构](docs/ARCHITECTURE.md)
- [设备协议](docs/PROTOCOL.md)
- [模块索引](docs/MODULES.md)
- [测试说明](docs/TESTING.md)
- [UI 规范](docs/UI.md)
- [硬件平台](docs/hardware/ESP32-S3-RLCD-4.2.md)

## 工程亮点

- App / Service / Driver / BSP 分层清楚，页面不直接访问底层硬件或 WebSocket transport。
- `AudioService` 使用 token 模型管理录音和播放资源，避免多模块抢占 I2S/codec。
- `SRService` 只负责 WakeNet、Voice Activity 和 AFE PCM 发布，不创建云端会话。
- `Session` 作为设备侧 AI Session owner，维护 session/turn/output 上下文并保护迟到消息。
- `WebSocketTask` 收口 WebSocket text/binary frame 搬运，业务协议由 `Protocol + Session` 处理。
- RLCD 1bit 发送缓冲使用内部 DMA 内存，降低音频/SR/Wi-Fi 并发刷屏时的 no-mem 风险。
