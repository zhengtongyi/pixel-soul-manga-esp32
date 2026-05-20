# Pixel Soul Manga 文档导航

本目录按“先理解产品，再看架构，再看模块和验收”的顺序阅读。

## 产品与需求

- [PRD](PRD.md)：产品定位、页面结构、按键和 AI Footer 交互。
- [设备接入业务需求](设备接入--业务需求.md)：设备侧接入云端 AI 的业务场景和验收边界。
- [UI 规范](UI_SPEC.md)：1bit 黑白屏 UI 规则。

## 架构与设计

- [技术设计](TECHNICAL_DESIGN.md)：整体软件分层和模块职责。
- [设备接入设计开发要求](设备接入--设计开发要求.md)：AIService、SRService、AudioService、WebSocket 协议和打断策略。
- [App 与 Service 逻辑架构梳理](设备接入--App与Service逻辑架构梳理.md)：App 层与 Service 层的边界说明。
- [端云协议摘要](端云协议摘要.md)：设备仓库内保留的 cloud_new 协议摘要。

## 展示与验收

- [项目展示说明](项目展示说明.md)：面向公开仓库和面试阅读的项目概览。
- [项目验收记录](项目验收记录.md)：构建、实机和端云场景的摘要记录。
- [推送 Gitee 前仓库整理任务清单](推送Gitee前仓库整理任务清单.md)：本次公开前整理任务和检查项。

## 模块说明

- [AIService 模块说明](../components/service/src/ai/AI_SERVICE_MODULE.md)
- [Display 模块说明](../components/display/DISPLAY_MODULE.md)

云端 AI 服务不再放在本仓库，详见 `pixel-soul-cloud-new`：<https://gitee.com/zhengtongyi/pixel-soul-cloud-new>
