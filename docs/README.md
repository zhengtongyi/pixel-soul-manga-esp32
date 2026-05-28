# Pixel Soul Manga 文档导航

本目录只保留面向公开阅读的项目说明、使用说明、架构说明和验收摘要。阶段性开发过程、设备接入过程和推送前整理记录已归档到 `archive/`，不作为主阅读路径。

## 快速了解

- [项目展示说明](项目展示说明.md)：项目概览、功能概览、工程亮点和演示路径。
- [产品 PRD](PRD.md)：产品定位、页面结构、按键和 AI Footer 需求。
- [项目公开验收摘要](项目验收记录.md)：长期验收范围和回归入口。

## 使用与运行

- [环境搭建说明](环境搭建说明.md)：ESP-IDF v5.5.3 环境、依赖恢复、编译、烧录和串口监视。
- [端云协议摘要](端云协议摘要.md)：设备侧需要理解的 WebSocket JSON + binary PCM 协议边界。

## 架构与交互

- [技术设计](TECHNICAL_DESIGN.md)：设备侧整体软件分层和模块职责。
- [交互逻辑](交互逻辑.md)：页面导航、按键语义、AI Footer、多轮对话、打断和退出。
- [UI 规范](UI_SPEC.md)：400x300 1bit 黑白屏 UI、Footer、字体和页面规则。

## 硬件平台

- [ESP32-S3-RLCD-4.2](hardware/ESP32-S3-RLCD-4.2.md)：硬件平台、屏幕、音频、传感器和参考资料。

## 模块说明

- [AppApplication 模块说明](../components/app_application/APP_APPLICATION_MODULE.md)
- [SRService 模块说明](../components/service/src/sr/SR_SERVICE_MODULE.md)
- [WebSocketTask 模块说明](../components/service/src/websocket/WEBSOCKET_TASK_MODULE.md)
- [Display 模块说明](../components/display/DISPLAY_MODULE.md)

## 归档资料

归档资料保留开发过程和整理过程记录，默认不作为公开阅读主路径；其中阶段性状态记录可能与当前主文档不一致。

```text
archive/device-cloud-integration/  设备接入阶段需求、设计和架构梳理
```

云端 AI 服务已拆分到独立仓库：<https://gitee.com/zhengtongyi/pixel-soul-cloud-new>
