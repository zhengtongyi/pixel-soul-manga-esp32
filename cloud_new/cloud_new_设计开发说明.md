# cloud_new 设计开发说明

本文描述 `cloud_new` 的实际分层、数据流和文档索引。这里记录的是当前实现契约，不写理想化蓝图。

## 1. 当前分层

```text
clients
  -> pipeline
  -> app
  -> server
scripts
tests
```

### 1.1 clients

职责：

1. 对接真实 provider。
2. 只处理本模块输入输出。
3. 不感知设备协议和 WebSocket。

主要文档：

| 文档 | 作用 |
|---|---|
| [clients/CLIENT_OVERVIEW.md](./clients/CLIENT_OVERVIEW.md) | clients 总览 |
| [clients/asr_client/client_qwen3_local_说明.md](./clients/asr_client/client_qwen3_local_说明.md) | ASR client 说明 |
| [clients/agent_client/agent_client_说明.md](./clients/agent_client/agent_client_说明.md) | Agent client 说明 |
| [clients/tts_client/client_gpt_sovits_api_说明.md](./clients/tts_client/client_gpt_sovits_api_说明.md) | TTS client 说明 |

### 1.2 pipeline

职责：

1. 负责 ASR -> pre_agent_router -> Agent stream -> TTS 的业务编排。
2. 不持有设备连接。
3. 不生成 WebSocket 协议。
4. 只输出 pipeline 结果和 chunk。

主要文档：

| 文档 | 作用 |
|---|---|
| [pipeline/voice_pipeline_业务需求.md](./pipeline/voice_pipeline_业务需求.md) | VoicePipeline 业务需求 |
| [pipeline/voice_pipeline_设计开发说明.md](./pipeline/voice_pipeline_设计开发说明.md) | VoicePipeline 设计开发说明 |

### 1.3 app

职责：

1. 接收设备连接。
2. 维护 `Gateway / DeviceSession / factory`。
3. 负责设备协议 JSON/binary 封装。
4. 维护当前进程内连接生命周期。

主要文档：

| 文档 | 作用 |
|---|---|
| [app/app_业务需求.md](./app/app_业务需求.md) | app 层业务需求 |
| [app/app_设计开发说明.md](./app/app_设计开发说明.md) | app 层设计开发说明 |

### 1.4 server

职责：

1. 提供真实 WebSocket 监听入口。
2. 把具体 WebSocket 框架适配成 app 层可用 transport。
3. 不处理业务消息语义。

相关文档：

| 文档 | 作用 |
|---|---|
| [app/app_设计开发说明.md](./app/app_设计开发说明.md) | server 入口和 transport 适配 |

### 1.5 scripts

职责：

1. 管理本地开发进程启动/关闭。
2. 串行启动 Hermes gateway、GPT-SoVITS API、cloud_new WebSocket server。
3. 按 PID 文件和端口状态确认进程启动/关闭结果。
4. 不进入设备协议、pipeline 编排或 provider client 实现。

主要入口：

```bash
bash cloud_new/scripts/start_cloud_new.sh
bash cloud_new/scripts/stop_cloud_new.sh
```

约束：

1. app / server / factory 不自动启动或停止外部服务。
2. 单项脚本只停止明确由脚本管理或命令行匹配的进程。
3. 当前脚本只面向 WSL `Ubuntu-24.04-PIXEL` 内 bash 使用。

### 1.6 tests

职责：

1. 用 unit / contract / integration 覆盖模块边界。
2. 真实 provider 可用性用 smoke 验证。
3. 默认测试不依赖真实外部服务。

主要文档：

| 文档 | 作用 |
|---|---|
| [测试策略.md](./测试策略.md) | 测试分层和 smoke 规则 |

## 2. 真实数据流

当前主链路按以下顺序组织：

```text
connect
  -> Gateway 校验 device_id/input_audio_config/output_audio_config 并创建 DeviceSession
  -> DeviceSession 采用设备侧 session_id / turn_id，处理 hello / audio / cancel / end
  -> VoicePipeline 处理 ASR / Agent / TTS
  -> DeviceSession 封装下行 JSON / binary
  -> server 只负责真实 WebSocket frame 适配
```

关键约束：

1. `agent_session_key` 不下发设备。
2. `pipeline` 不知道 WebSocket。
3. `app` 不直接调用 provider raw API。
4. `server` 不处理业务语义。
5. `scripts` 只管理本地进程，不进入 app 业务主线。
6. `tests` 默认不用真实 provider 代替结论。
7. `cancel` 只取消当前 turn/播放等待，`end` 才结束 active session。
8. 云端主动关闭连接使用 `disconnect(reason=...)` 下发原因。
9. `session_id / turn_id` 由设备生成，Cloud 只校验、采用和回显。
10. `end.session_id` 必须匹配当前 active session，避免迟到 end 误关当前连接。
11. 断线 cleanup 的下行发送使用 best-effort；内部状态和 worker 清理必须完成。
12. 设备可见错误不透传 provider 原始异常细节。
13. 非法 audio metadata 后会 best-effort 丢弃紧随 binary，避免协议流错位。

## 3. 设计原则

1. 线性主线优先，少抽象。
2. 模块只做自身职责。
3. 上层只依赖下层最小 SDU。
4. 真实 provider 能力必须靠 smoke 结论确认。
5. 文档记录实际实现，不预留空架构。

## 4. 开发顺序

推荐顺序是：

1. 先改 `clients`，保证 provider 输入输出稳定。
2. 再改 `pipeline`，把业务编排跑通。
3. 再改 `app`，封装协议和连接生命周期。
4. 最后补 `server` 和真实 smoke。

这个顺序和当前代码结构一致，不按抽象先行。

## 5. 文档导航

| 主题 | 文档 |
|---|---|
| 顶层业务需求 | [cloud_new_业务需求.md](./cloud_new_业务需求.md) |
| 顶层设计开发说明 | 本文 |
| app 业务需求 | [app/app_业务需求.md](./app/app_业务需求.md) |
| app 设计开发说明 | [app/app_设计开发说明.md](./app/app_设计开发说明.md) |
| pipeline 业务需求 | [pipeline/voice_pipeline_业务需求.md](./pipeline/voice_pipeline_业务需求.md) |
| pipeline 设计开发说明 | [pipeline/voice_pipeline_设计开发说明.md](./pipeline/voice_pipeline_设计开发说明.md) |
| 测试策略 | [测试策略.md](./测试策略.md) |
