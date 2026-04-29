---
name: esp-idf-build
description: "ESP-IDF v5.5.3 项目构建与烧录 (esp32s3, PowerShell)。当用户提到 build, 编译, flash, 烧录, idf.py, 构建 或 ESP32 项目时，自动加载本技能。使用其中定义的环境路径和命令。"
allowed-tools:
  - "Bash(powershell.exe:*)"
---

# ESP-IDF 项目构建环境

本 skill 提供当前 ESP-IDF 项目的构建环境配置和命令模板，Claude 可据此执行或指导相关构建操作。

## 环境信息

| 项目          | 路径/值                                               |
| ----------- | -------------------------------------------------- |
| ESP-IDF 根目录 | `D:\Tools\ESP-IDF\v5.5.3\esp-idf`                  |
| 工具链目录       | `C:\Espressif\tools`                               |
| Python 虚拟环境 | `C:\Espressif\tools\python\v5.5.3\venv`            |
| 当前项目路径      | `D:\Tools\ESP-IDF\projects\pixel-soul-manga-esp32` |
| 目标芯片        | `esp32s3`                                          |

## 重要约束

- **必须使用 PowerShell**，不能使用 bash/MSYS2。MSYS2 的环境变量会与 ESP-IDF 工具链冲突。
- 在 MSYS2 中执行会得到 `MSys/Mingw is no longer supported` 错误并静默失败。
- 必须通过官方提供的 `Microsoft.v5.5.3.PowerShell_profile.ps1` 激活环境。

## 构建命令（逐步执行）

在 **PowerShell** 终端中依次执行：

```powershell

# 第一步：激活 ESP-IDF 工具链

. 'C:\Espressif\tools\Microsoft.v5.5.3.PowerShell_profile.ps1'

# 第二步：进入项目目录

Set-Location 'D:\Tools\ESP-IDF\projects\pixel-soul-manga-esp32'

# 第三步：开始编译

idf.py build
