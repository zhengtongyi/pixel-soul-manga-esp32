# Pixel Soul Manga ESP32

Pixel Soul Manga 是一个基于 ESP32-S3 的 400x300 横屏 1bit 黑白反射屏桌面 AI 宠物终端。设备侧负责 UI、按键、传感器、音频采集/播放、唤醒词、AFE 音频流、WebSocket 协议和 AI Footer 交互；云端 AI 服务已拆分到独立仓库。

云端仓库：<https://gitee.com/zhengtongyi/pixel-soul-cloud-new>

## 当前状态

- 三主页面：`Home / Game / Info`，通过 `PageManager` 切换。
- 全局 AI Footer：支持 `LISTENING / THINKING / SPEAKING / ERROR` 等短状态展示。
- 输入：`BOOT_KEY` 单击翻页、双击回 Home、长按进入或退出 AI；`KEY` 在 Game 页计分。
- 设备基础服务：Button、Network、Sensor、Time、Audio、SR、AI、Cloud protocol。
- AI 语音闭环：唤醒词进入会话，设备持续上传 AFE 后单通道 PCM，云端完成 endpointing 并返回文本和 PCM，设备播放 TTS。
- 关键交互：多轮对话、等待/播放期间打断、主动退出、超时降级、`AI BUSY` 可恢复提示。
- 显示稳定性：RLCD 1bit 发送缓冲改为内部 DMA 内存，避免 AI/SR/Wi-Fi 并发时刷屏 no-mem panic。

## 仓库边界

本仓库只提交 ESP32-S3 设备固件、设备侧协议和设备侧文档。

不提交：

- `cloud_new/`：本地可保留作联调备份，正式云端代码见独立仓库。
- `managed_components/`：由 ESP-IDF Component Manager 根据 `main/idf_component.yml` 和 `dependencies.lock` 恢复。
- 本地 build、日志、模型、真实 `.env`、测试 record、个人音色样本。

## 快速开始

推荐环境：

- Windows 10/11
- ESP-IDF v5.5.3
- 目标芯片：ESP32-S3
- 终端：ESP-IDF PowerShell

```powershell
. 'C:\Espressif\tools\Microsoft.v5.5.3.PowerShell_profile.ps1'
idf.py build
idf.py -p COMx flash monitor
```

`COMx` 替换为实际串口，例如 `COM6`。monitor 中使用 `Ctrl + ]` 退出。

默认 AI 云端地址是本地联调示例，正式运行可在构建时覆盖：

```powershell
idf.py -DAI_SERVICE_CLOUD_URI="ws://<cloud-host>:8765" build
```

## 目录结构

```text
main/                  ESP-IDF app_main 入口
components/
  app_application/     页面流程、App 事件和 AI Footer 业务编排
  display/             RLCD / LVGL 显示适配
  service/             Button、Network、Audio、SR、AI、Cloud 等基础服务
  test/                设备侧 smoke / component 测试入口
docs/                  产品、架构、验收和展示文档
```

## 文档入口

- [项目展示说明](docs/项目展示说明.md)
- [文档导航](docs/README.md)
- [环境搭建说明](docs/环境搭建说明.md)
- [交互逻辑](docs/交互逻辑.md)
- [项目公开验收摘要](docs/项目验收记录.md)
- [端云协议摘要](docs/端云协议摘要.md)
- [产品 PRD](docs/PRD.md)
- [技术设计](docs/TECHNICAL_DESIGN.md)
- [UI 规范](docs/UI_SPEC.md)

## 面试可讲重点

- 在资源受限 ESP32-S3 上把 UI、音频、WakeNet/AFE 流、Wi-Fi 和 WebSocket AI 链路做成可运行闭环。
- 用 `AudioService` token 模型统一管理录音和播放，避免多模块抢占 I2S/codec。
- 用 `AIService` 统一处理 session、turn、打断、迟到结果丢弃、busy 恢复和 UI 状态投影。
- 用 `SRService` 承接 ESP-SR 唤醒词和 AFE mono PCM stream，不让页面或按键层直接抢麦克风。
- 端云拆仓后，设备侧仍保留窄协议边界，第三方 API key 和 `agent_session_key` 不落端。
