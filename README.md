# Pixel Soul Manga

**Pixel Soul Manga** 是一个基于 ESP32-S3、400×300 横屏 1bit 黑白反射屏、双按键、音频外设与自研云端 AI 的桌面漫画风 AI 宠物终端项目。

当前文档基线：**v0.6 cloud_new 设备接入准备**。

## 快速开始

```powershell
& 'C:\Espressif\tools\Microsoft.v5.5.3.PowerShell_profile.ps1'
idf.py build
idf.py -p COMx flash monitor
```

## 当前版本入口

- 产品目标：`docs/PRD.md`
- 技术架构：`docs/TECHNICAL_DESIGN.md`
- UI 规范：`docs/UI_SPEC.md`
- 设备接入业务需求：`docs/设备接入--业务需求.md`
- 设备接入设计开发要求：`docs/设备接入--设计开发要求.md`
- 云端新模块：`cloud_new/cloud_new_设计开发说明.md`
- 云端测试策略：`cloud_new/测试策略.md`

## 设备侧模块现状

- `AIService`：已接入 `ws_client`、下行播放、固定时长录音 turn。
- `AudioService`：已作为音频输入/输出统一入口，代码位于 `components/service/src/audio_service.c` 和 `components/service/include/audio_service.h`。
- `ws_client / cloud_transport / cloud_protocol`：已作为设备侧 cloud_new WebSocket 协议链路。
- `SRService`：已落地服务入口和 `sr_ringbuf` 依赖；真实 ESP-SR/VAD 唤醒词、防抖、pre-roll 和播放防自激继续作为下一阶段接入任务。

## 文档目录

```text
README.md
AGENTS.md
CHANGELOG.md
docs/
  PRD.md
  TECHNICAL_DESIGN.md
  UI_SPEC.md
  设备接入--业务需求.md
  设备接入--设计开发要求.md
  设备接入--AIService开发计划.md
  设备接入--AIService录音接入开发计划.md
  diagrams/
  ui/
cloud_new/
  cloud_new_业务需求.md
  cloud_new_设计开发说明.md
  测试策略.md
```
