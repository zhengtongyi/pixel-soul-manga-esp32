# Pixel Soul Manga

**Pixel Soul Manga** 是一个基于 ESP32-S3、400×300 横屏 1bit 黑白反射屏、双按键、音频外设与自研云端 AI 的桌面漫画风 AI 宠物终端项目。

当前文档基线：**v0.5-interaction**。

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
- 验收标准：`docs/ACCEPTANCE.md`
- 当前完成记录：`docs/PROGRESS.md`

## 文档目录

```text
README.md
AGENTS.md
CHANGELOG.md
docs/
  PRD.md
  TECHNICAL_DESIGN.md
  UI_SPEC.md
  ACCEPTANCE.md
  DECISIONS.md
  RISK_REGISTER.md
  ARCHITECTURE.md
  PROGRESS.md
  LEGACY_CODE_INVENTORY.md
  diagrams/
  ui/
cloud/docs/
  CLOUD_ARCHITECTURE.md
  CLOUD_PROTOCOL.md
  CLOUD_API.md
```
