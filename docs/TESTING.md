# 测试说明

本文保留长期有效的测试入口。阶段性测试记录、原始串口日志、record、模型和音频输出不进入仓库。

## 推送前建议

```powershell
. 'C:\Espressif\tools\Microsoft.v5.5.3.PowerShell_profile.ps1'
idf.py build
git diff --check
```

Host/static 测试：

```powershell
Get-ChildItem components\app_application\test\test_*.py |
  Sort-Object Name |
  ForEach-Object { python $_.FullName }

Get-ChildItem components\service\src\session\test\test_*.py |
  Sort-Object Name |
  ForEach-Object { python $_.FullName }

Get-ChildItem components\service\src\sr\test\test_*.py |
  Sort-Object Name |
  ForEach-Object { python $_.FullName }
```

可按模块只运行对应目录下的 `test_*.py`。

## 模块测试范围

| 模块 | 覆盖重点 |
|---|---|
| AppApplication | 页面切换、Footer、AI model 投影、KEY 本地打断、SessionController 边界。 |
| Session | session_start/wake_start、turn_new、output_text、turn_done、timeout、turn_terminate、迟到消息丢弃。 |
| Protocol | JSON 构建/解析、固定 media config、错误结构。 |
| WebSocketTask | connect、JSON 收发、binary ringbuf、timeout、close/error。 |
| SRService | WakeNet/AFE 主链路、Voice Activity gate、vad_cache/pre-roll、播放期 profile。 |
| TTSPlayer | PCM ringbuf 播放、clear/stop、ducking、播放 snapshot。 |
| Display | LVGL flush last guard，避免单帧多次整屏发送。 |

## ESP-IDF 设备侧测试

设备侧 C 测试入口由 `main/app_main.c` 和 `components/test` 根据测试宏选择。普通固件构建不启用测试宏，直接启动正常 App。

常见流程：

```powershell
idf.py build
idf.py -p COMx flash monitor
```

本仓库不提供一键部署脚本；涉及真实设备的 build、flash 和 monitor 由开发者按本机串口与 ESP-IDF 环境执行。

具体测试宏和场景请查看：

```text
components/test/include/test_config_local.h
components/test/src/
components/service/src/session/test/smoke/README.md
```

## Session smoke

Session smoke 用于验证设备侧协议和真实/模拟云端交互。文档入口：

```text
components/service/src/session/test/smoke/README.md
```

该 smoke 包含：

- `session_start` 第一帧。
- `wake_start` 在 binary PCM 前发送。
- `turn_new / output_text / binary PCM / turn_done` 主链路。
- replacement、stop/local interrupt、noise、timeout 等边界。
- `audio_brownian_noise.wav` 低噪声尾音场景。

## 测试产物

长期保留：

- 测试源码。
- smoke README。
- 小型内嵌测试 PCM fixture。

不提交：

- `build/`。
- 串口原始日志。
- 云端 provider record。
- 真实模型、音色、密钥和临时音频输出。
