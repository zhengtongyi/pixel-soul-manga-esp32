# Pixel Soul Manga ESP32 文档

本目录保留面向公开阅读的最终文档。阶段性计划、测试流水、联调过程记录和临时展示稿不作为主阅读路径；长期有效的信息已经合并到下面这些文档。

## Demo / Showcase

- 演示视频：<https://www.bilibili.com/video/BV1LdEs62EFB/>
- 演示封面：[assets/demo-cover.jpg](assets/demo-cover.jpg)

演示 mp4 文件仅作为发布素材保存在本地测试产物目录，不进入设备仓库；GitHub 首页通过封面图跳转到 B 站视频。

## 相关仓库

| 仓库 | 职责 | GitHub | Gitee |
| --- | --- | --- | --- |
| 设备固件 | ESP32-S3 固件、设备侧协议和设备侧文档 | [pixel-soul-manga-esp32](https://github.com/zhengtongyi/pixel-soul-manga-esp32) | [pixel-soul-manga-esp32](https://gitee.com/zhengtongyi/pixel-soul-manga-esp32) |
| 云端服务 | ASR、Agent、TTS 和 provider runtime | [pixel-soul-cloud-new](https://github.com/zhengtongyi/pixel-soul-cloud-new) | [pixel-soul-cloud-new](https://gitee.com/zhengtongyi/pixel-soul-cloud-new) |
| Pi Agent Gateway | Pi Agent gateway/provider 运行仓库 | [pixel-soul-pi-agent-gateway](https://github.com/zhengtongyi/pixel-soul-pi-agent-gateway) | [pixel-soul-pi-agent-gateway](https://gitee.com/zhengtongyi/pixel-soul-pi-agent-gateway) |

本设备仓库只包含 ESP32 端固件和设备侧文档；云端服务和 Pi Agent Gateway 都是独立仓库。

## 推荐阅读顺序

1. [快速开始](GETTING_STARTED.md)：开发环境、依赖恢复、编译、烧录和串口监视。
2. [产品 PRD](PRD.md)：产品定位、页面结构、按键语义和 AI Footer 行为。
3. [系统架构](ARCHITECTURE.md)：设备侧分层、启动流程、AI Session 链路和模块边界。
4. [设备协议](PROTOCOL.md)：设备实现的 `ai-session-ws/1` WebSocket JSON + binary PCM 协议。
5. [模块索引](MODULES.md)：各组件和 Service 模块说明文档入口。
6. [测试说明](TESTING.md)：host/static 测试、设备侧测试、smoke 测试和推送前建议。
7. [UI 规范](UI.md)：400x300 1bit 黑白屏、Footer、字体和页面布局规则。
8. [硬件平台](hardware/ESP32-S3-RLCD-4.2.md)：ESP32-S3-RLCD-4.2 硬件、屏幕、音频和传感器。

## 目录约定

```text
docs/
  README.md              文档导航
  GETTING_STARTED.md     构建和运行
  PRD.md                 产品需求
  ARCHITECTURE.md        系统架构
  PROTOCOL.md            设备协议
  MODULES.md             模块索引
  TESTING.md             测试说明
  UI.md                  UI 规范
  assets/                README 和公开展示使用的小型图片资产
  hardware/              硬件资料
  ui/                    UI 视觉草图和图片资产说明
```

模块级文档放在模块目录内，便于读源码时就近查看；`MODULES.md` 提供统一索引。
