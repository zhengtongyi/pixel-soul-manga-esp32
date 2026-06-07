# 快速开始

本文说明如何构建设备侧固件，并将固件烧录到 ESP32-S3 设备。

## 开发环境

```text
操作系统：Windows 10/11
ESP-IDF：v5.5.3
目标芯片：ESP32-S3
推荐终端：ESP-IDF PowerShell
```

推荐使用 Espressif 官方 Windows 安装器安装 ESP-IDF。下文的 `C:\Espressif` 是官方安装器常见默认路径；如果安装到了其他目录，请替换为实际路径。

## 依赖恢复

本仓库不提交 `managed_components/`。首次构建时，ESP-IDF Component Manager 会根据以下文件自动下载依赖：

```text
main/idf_component.yml
dependencies.lock
```

主要 managed components：

```text
espressif/button
espressif/esp_codec_dev
espressif/esp-sr
lvgl/lvgl
```

clone 后看不到 `managed_components/` 是正常现象。执行 `idf.py build` 后，该目录会由 ESP-IDF 自动生成。

## 编译

```powershell
. 'C:\Espressif\tools\Microsoft.v5.5.3.PowerShell_profile.ps1'
idf.py build
```

默认固件构建不需要指定云端地址。云端 ASR/Agent/TTS provider 不在本仓库内启动。

## 烧录和监视

```powershell
idf.py -p COMx flash
idf.py -p COMx monitor
```

也可以合并执行：

```powershell
idf.py -p COMx flash monitor
```

`COMx` 替换为实际串口，例如 `COM6`。退出 monitor：

```text
Ctrl + ]
```

本仓库不提供本地一键部署脚本，也不提交个人串口配置。构建、烧录和串口监视由开发者在本机 ESP-IDF 环境中执行。

## 清理构建目录

```powershell
idf.py clean
idf.py fullclean
```

`build/`、`build_*/`、日志和本地运行产物不应提交。

## 常见问题

### 找不到 `idf.py`

确认已经在 ESP-IDF PowerShell 中激活环境，或者手动执行：

```powershell
. 'C:\Espressif\tools\Microsoft.v5.5.3.PowerShell_profile.ps1'
```

### 串口被占用

关闭其他串口工具，例如 monitor、串口助手、烧录工具，然后重新执行：

```powershell
idf.py -p COMx flash monitor
```

### `managed_components` 下载慢

首次构建会下载 ESP-IDF 组件依赖。请确认网络可访问 ESP Component Registry，必要时配置代理。

### 云端服务在哪里

设备侧仓库不提交云端实现。云端服务和 Pi Agent Gateway 位于独立仓库：

| 仓库 | GitHub | Gitee |
| --- | --- | --- |
| 云端服务 | <https://github.com/zhengtongyi/pixel-soul-cloud-new> | <https://gitee.com/zhengtongyi/pixel-soul-cloud-new> |
| Pi Agent Gateway | <https://github.com/zhengtongyi/pixel-soul-pi-agent-gateway> | <https://gitee.com/zhengtongyi/pixel-soul-pi-agent-gateway> |

设备侧只保留协议边界和端侧实现，详见 [设备协议](PROTOCOL.md)。
