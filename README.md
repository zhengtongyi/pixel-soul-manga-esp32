# Pixel Soul Manga ESP32

Pixel Soul Manga 是一个基于 ESP32-S3 的 400x300 横屏 1bit 黑白反射屏桌面宠物终端。设备侧负责 UI、按键、传感器、音频采集/播放、唤醒词、AFE 音频流和 WebSocket IO；云端 AI 服务已拆分到独立仓库。

云端仓库：<https://gitee.com/zhengtongyi/pixel-soul-cloud-new>

## 当前状态

- 三主页面：`Home / Game / Info`，通过 `PageManager` 切换。
- 输入：`BOOT_KEY` 单击翻页、双击回 Home、长按当前忽略；`KEY` 在 Game 页计分，Info 页超长按进入配网。
- 设备基础服务：Button、Network、Sensor、Time、Audio、SR、WebSocketTask。
- SR 链路：WakeNet 命中后输出 wake event，并提供 AFE 后 16kHz mono PCM stream。
- WebSocketTask：负责 WebSocket text/binary frame 的收发、close/error 事件和 audio ringbuf 搬运，不承载业务协议。
- 显示稳定性：RLCD 1bit 发送缓冲改为内部 DMA 内存，避免音频/SR/Wi-Fi 并发时刷屏 no-mem panic。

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

默认固件构建不需要指定云端地址。WebSocketTask 设备侧 smoke 测试使用源码内测试宏配置测试项和 URI。

## 目录结构

```text
main/                  ESP-IDF app_main 入口
components/
  app_application/     页面流程、App 事件和页面数据投影
  display/             RLCD / LVGL 显示适配
  service/             Button、Network、Audio、SR、WebSocketTask 等基础服务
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

- 在资源受限 ESP32-S3 上把 UI、音频、WakeNet/AFE 流、Wi-Fi 和 WebSocket IO 拆成可运行的设备侧基础链路。
- 用 `AudioService` token 模型统一管理录音和播放，避免多模块抢占 I2S/codec。
- 用 `WebSocketTask` 收口 WebSocket text/binary frame 收发、close/error 事件和 audio ringbuf 搬运。
- 用 `SRService` 承接 ESP-SR 唤醒词和 AFE mono PCM stream，不让页面或按键层直接抢麦克风。
- 端云拆仓后，设备侧仍保留窄协议边界，第三方 API key 和 `agent_session_key` 不落端。
