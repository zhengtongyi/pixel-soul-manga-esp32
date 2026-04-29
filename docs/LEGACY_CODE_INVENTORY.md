# LEGACY_CODE_INVENTORY - Existing Code Inventory

本文盘点当前仓库 `assets/ai_robot.zip` 与 `assets/LLM_Agent.zip` 中可服务于 Pixel Soul Manga 的既有代码资产。目标是补齐 Day 1 任务 1-3：明确已有能力、复用等级、迁移目标和当前边界。

归档说明：

- 当前仓库内资产包：`assets/ai_robot.zip`、`assets/LLM_Agent.zip`。
- 历史原始来源：`D:\Tools\ESP-IDF\projects\ai_robot`、`D:\Tools\ESP-IDF\projects\LLM_Agent`。
- 后续迁移以 `assets/*.zip` 为准，不再依赖外部工程目录是否仍存在。

当前结论：旧工程不作为正式工程继续开发，只作为 legacy/reference 资产库。新项目仍以 `pixel-soul-manga-esp32` 的 v0.5 架构为准：`Home / Game / Info` 三主页面 + 全局 `AI Footer / ChatOverlay`。

## 盘点结论

| 资产方向 | 主要来源 | 当前价值 | 复用等级 | 新项目目标模块 |
|---|---|---|---|---|
| Wi-Fi 配网与联网 | `assets/ai_robot.zip!components/wifi/*` | AP 配网、HTTP/DNS 配网页、NVS 凭据、连接状态查询 | 高 | `app_network_service` |
| 音频采集 | `assets/ai_robot.zip!components/audio/*`、`assets/ai_robot.zip!components/board/*` | ES7210/ES8311、I2S、16k/16bit/mono 输入基线 | 中高 | `app_audio_service`、`app_audio_capture` |
| 音频播放 | `assets/ai_robot.zip!components/audio/*`、`assets/ai_robot.zip!components/speech/*` | 16k/16bit/mono 输出、TTS 播放 ringbuffer 参考 | 中高 | `app_audio_service`、`app_audio_playback` |
| 端侧 Cloud/WebSocket | `assets/ai_robot.zip!components/cloud/*` | WebSocket、JSON 控制帧、binary PCM、收发 ringbuffer | 中 | `app_ai_service`、`CustomCloudAIClient` |
| 唤醒词与 Speech 状态 | `assets/ai_robot.zip!components/speech/*`、`assets/ai_robot.zip!components/session_manager/*` | WakeNet/VAD/TTS 状态机参考 | 中 | `app_wake_word_service`、`ChatOverlayController` 参考 |
| 云端 WebSocket ASR | `assets/LLM_Agent.zip!ws_server.py`、`assets/LLM_Agent.zip!audio_session.py` | 单连接服务、VAD、ASR final、debug wav、断连 watchdog | 中高 | Pixel Soul Cloud 初版 |
| 云端 ASR 引擎 | `assets/LLM_Agent.zip!asr_engine.py`、`assets/LLM_Agent.zip!qwen3_asr_backend.py` | ASR backend 抽象、Qwen3-ASR 接入 | 中 | Cloud ASR Service |
| 云端 VAD | `assets/LLM_Agent.zip!silero_vad_adapter.py` | Silero ONNX VAD，16k mono PCM 基线 | 高 | Cloud VAD Service |
| LLM/TTS 实验 | `assets/LLM_Agent.zip!requirements.txt` | OpenAI/VoxCPM 依赖记录；`demo/*` 未随当前压缩包归档 | 低到中 | 后续 Cloud LLM/TTS Service |

## ai_robot 端侧资产

### 1. Wi-Fi 配网

代码位置：

- `assets/ai_robot.zip!components/wifi/wifi_prov.h`
- `assets/ai_robot.zip!components/wifi/wifi_prov.c`
- `assets/ai_robot.zip!components/wifi/nvs_manager.*`
- `assets/ai_robot.zip!components/wifi/http_server.*`
- `assets/ai_robot.zip!components/wifi/dns_server.*`
- `assets/ai_robot.zip!components/wifi/wifi_prov_page.*`

当前能力：

- 已有 `wifi_prov_init()`、`wifi_prov_start()`、`wifi_prov_connect()`、`wifi_prov_reset()`。
- 支持保存 Wi-Fi 凭据到 NVS。
- 支持 AP 配网模式、HTTP 配网页和 DNS 引导。
- 支持查询连接状态、SSID 和 IP。

复用建议：

- 复用等级：高。
- 不直接暴露旧 `wifi_prov_*` 给页面层。
- 在新项目中封装为 `NetworkService`：初始化、连接状态、IP 查询、配网入口、重置凭据。
- 后续 Info 页只读取 `NetworkService` 状态，不直接调用 `wifi_prov_get_connected_info()`。

主要风险：

- 旧配网页和当前 1bit UI 无直接关系，不能把配网 UI 逻辑塞进 `app_ui`。
- 事件命名需适配当前 `APP_EVENT_WIFI_CONNECTED` / `APP_EVENT_WIFI_DISCONNECTED`。

### 2. 音频采集

代码位置：

- `assets/ai_robot.zip!components/audio/include/audio_input.h`
- `assets/ai_robot.zip!components/audio/audio_input.c`
- `assets/ai_robot.zip!components/audio/audio_codec_drv.*`
- `assets/ai_robot.zip!components/board/include/esp_board_init.h`
- `assets/ai_robot.zip!components/board/esp_board_init.c`
- `assets/ai_robot.zip!docs/device_asr_baseline_and_agc_criteria_2026-04-20.md`

当前能力：

- `audio_input_config_t` 已定义 `sample_rate`、`channels`、`bits_per_sample`、`frame_samples`、`mic_select`、`mic_gain_db`。
- 当前 ASR 可用基线记录为 `16000 Hz / 1ch / 16-bit PCM`。
- 默认麦克风为 `MIC1`，输入增益参考为 `30 dB`。
- 底层通过 board/audio codec 抽象管理 ES7210/ES8311、I2S 和 codec 读写。

复用建议：

- 复用等级：中高。
- `audio_input_*` 可作为 `AudioCaptureService` 的底层实现。
- 上层只暴露 `start_capture()`、`read_frame()`、`stop_capture()` 和音频格式查询。
- 录音数据进入 `CustomCloudAIClient` 或 `AudioService`，不要由 UI 或 PageManager 直接读取。

主要风险：

- 旧模块注释明确当前 audio 模块非内部线程安全，调用方必须串行化 init/start/read/stop/deinit。
- P0 不要引入 AGC。AGC 仅在远近距离、音量差异或固定增益副作用成为主要问题时再评估。

### 3. 音频播放

代码位置：

- `assets/ai_robot.zip!components/audio/include/audio_output.h`
- `assets/ai_robot.zip!components/audio/audio_output.c`
- `assets/ai_robot.zip!components/speech/include/speech.h`
- `assets/ai_robot.zip!components/speech/include/speech_cfg.h`

当前能力：

- `audio_output_config_t` 支持 `sample_rate`、`channels`、`bits_per_sample`、`default_volume`。
- 提供 `audio_output_start()`、`audio_output_write()`、`audio_output_stop()`、音量和 PA 控制。
- Speech 层已有 TTS ringbuffer 播放配置参考。
- Speech 默认输出基线为 `16000 Hz / 1ch / 16-bit`。

复用建议：

- 复用等级：中高。
- `audio_output_*` 可作为 `AudioPlaybackService` 底层。
- TTS 播放由 `AudioService` 统一仲裁，避免录音和播放抢占 codec/I2S。
- P0 可先保留 UI Mock，P1 接播放本地 WAV，P2/P3 接云端 TTS。

主要风险：

- TTS 播放与麦克风采集可能共享音频总线，需要统一状态机。
- 不要让 `ChatOverlayController` 直接写 codec。

### 4. Cloud / WebSocket 传输

代码位置：

- `assets/ai_robot.zip!components/cloud/include/cloud.h`
- `assets/ai_robot.zip!components/cloud/cloud.c`
- `assets/ai_robot.zip!components/cloud/include/audio_stream_task.h`
- `assets/ai_robot.zip!components/cloud/audio_stream_task.c`
- `assets/ai_robot.zip!components/cloud/include/cloud_protocol.h`
- `assets/ai_robot.zip!components/cloud/cloud_protocol.c`

当前能力：

- `cloud_config_t` 包含 WebSocket URI、连接超时和发送超时。
- 支持文本帧和 binary 帧收发。
- `audio_stream_task` 支持连接状态、tx/rx ringbuffer、重连参数、文本/二进制发送和下行音频读取。
- 已有 `stream_config` JSON 构造参考。

复用建议：

- 复用等级：中。
- 旧 `cloud` 适合作为 `CustomCloudAIClient` 的传输层参考。
- 协议必须适配当前 `docs/CLOUD_PROTOCOL.md` 中的 AI Footer / ChatOverlay 语义。
- 下行事件需映射为 `APP_EVENT_AI_LISTENING`、`APP_EVENT_AI_THINKING`、`APP_EVENT_AI_SPEAKING`、`APP_EVENT_AI_REPLY_TEXT` 等。

主要风险：

- 旧协议偏 ASR 链路验证，不是最终 AI Footer 协议。
- 回调中的字符串指针生命周期是瞬时的，进入 EventBus 前必须复制或改为固定 payload。

### 5. Speech / Session 状态机

代码位置：

- `assets/ai_robot.zip!components/speech/speech.c`
- `assets/ai_robot.zip!components/speech/include/speech.h`
- `assets/ai_robot.zip!components/speech/include/speech_cfg.h`
- `assets/ai_robot.zip!components/session_manager/session_manager.c`
- `assets/ai_robot.zip!components/session_manager/include/session_manager.h`
- `assets/ai_robot.zip!main/demo/speech_demo.c`

当前能力：

- Speech 层有 WakeNet 模型名、输入输出格式、TTS 状态和唤醒事件。
- SessionManager 有会话状态和 uplink enabled 查询。
- `speech_demo.c` 已串起 Wi-Fi、audio_input、cloud_task、speech 的 Demo 流程。

复用建议：

- 复用等级：中。
- `speech_demo_run()` 只能作为流程参考，不迁入正式工程。
- 唤醒词能力后续拆为 `WakeWordService`。
- AI 会话状态归 `ChatOverlayController`，不沿用旧 Demo 里的主循环写法。

主要风险：

- 旧流程耦合度高，直接迁移会破坏当前 v0.5 的 PageManager / FooterBar / ChatOverlay 边界。

## LLM_Agent 云端资产

### 1. WebSocket Server

代码位置：

- `assets/LLM_Agent.zip!ws_server.py`

当前能力：

- 基于 `websockets` 提供单连接服务。
- 支持向设备发送 JSON：`asr_result`、`error`。
- 连接管理清晰，有 active connection 保护。

复用建议：

- 复用等级：中高。
- 可作为 Pixel Soul Cloud 初版 WebSocket 入口。
- 后续需扩展为 v0.5 协议：`hello`、`hello_ack`、`chat_start`、`state`、`ai_text`、TTS 音频或 URL。

### 2. Audio Session

代码位置：

- `assets/LLM_Agent.zip!audio_session.py`

当前能力：

- 接收 `stream_config` 文本帧。
- 接收 binary PCM。
- 使用 Silero VAD 做 speech confirmed。
- 支持 `LISTENING` / `STREAMING` / `IDLE` 状态。
- 保存 raw/enhanced debug wav，便于回听和诊断。
- 有断连 watchdog 和 no-audio timeout 处理。

复用建议：

- 复用等级：中高。
- 保留 VAD、debug wav、watchdog 思路。
- P0/P1 可先只返回 ASR final；P2/P3 再串 LLM/TTS。
- `display_text` 要在云端生成，避免设备端承担长文本裁剪语义。

主要风险：

- 当前 session 协议仍偏 `stream_config + binary PCM + asr_result`，与 v0.5 `AI Footer` 协议不完全一致。

### 3. ASR Engine / Qwen3-ASR

代码位置：

- `assets/LLM_Agent.zip!asr_engine.py`
- `assets/LLM_Agent.zip!qwen3_asr_backend.py`

当前能力：

- `ASREngine` 已抽象 backend，支持 start/feed/end。
- `Qwen3ASRBackend` 聚合 PCM 后在 end_stream 时识别。
- 当前 Qwen3-ASR backend 明确要求 `16000 Hz / mono / 16-bit PCM`。

复用建议：

- 复用等级：中。
- 可作为 `Cloud ASR Service` 初版。
- 后续应加入更稳定的错误码、耗时日志和 model availability 检查。

主要风险：

- 当前实现不是低延迟 partial ASR，更多是 end_stream 后 final。
- 模型依赖重，部署环境需要 GPU/模型文件，P0 不应把它作为设备 Demo 的硬前置。

### 4. Silero VAD

代码位置：

- `assets/LLM_Agent.zip!silero_vad_adapter.py`
- `models/silero-vad-onnx/silero_vad.onnx` 未随当前 `assets/LLM_Agent.zip` 归档，迁移前需另行补充模型文件或下载策略。

当前能力：

- ONNX Runtime 加载本地 Silero VAD。
- 支持 16k mono PCM16LE。
- 当前可用阈值参考为 `0.20`。
- 支持 rolling context 和 streaming inference。

复用建议：

- 复用等级：高。
- 可作为 Cloud VAD Service 的 P0/P1 方案。
- 与设备侧固定音频格式保持一致：`16000 Hz / 1ch / 16-bit`。

### 5. LLM / TTS 实验资产

代码位置：

- `assets/LLM_Agent.zip!requirements.txt`
- `demo/*` 未随当前 `assets/LLM_Agent.zip` 归档，仅作为历史外部实验资产记录。

当前能力：

- requirements 中已有 `openai`、`voxcpm`、`soundfile`、`websockets` 等依赖。
- demo 目录包含 LLM/TTS/评测实验脚本。

复用建议：

- 复用等级：低到中。
- 只作为技术验证参考，不直接进入 Pixel Soul Cloud 主链路。
- 后续正式服务层需统一封装为 `LLMService`、`TTSService`，并输出 `display_text` / `speak_text`。

主要风险：

- demo 脚本缺少统一服务接口、会话上下文和错误边界。
- P0 不做流式 LLM/TTS。

## 复用映射表

| Legacy 资产 | 新项目模块 | 处理策略 |
|---|---|---|
| `wifi_prov` | `NetworkService` | 封装复用 |
| `nvs_manager` | `NetworkService` / `StorageService` | 封装复用，先仅用于 Wi-Fi 凭据 |
| `audio_input` | `AudioCaptureService` | 封装复用 |
| `audio_output` | `AudioPlaybackService` | 封装复用 |
| `audio_codec_drv` / `board` | `AudioService` 底层 | 参考并迁移硬件初始化 |
| `cloud` / `audio_stream_task` | `CustomCloudAIClient` | 重构后复用传输层 |
| `cloud_protocol` | `CustomCloudAIClient` 协议工具 | 参考，需改为 v0.5 协议 |
| `speech` | `WakeWordService` / `AudioService` 参考 | 后续拆分迁移 |
| `session_manager` | `ChatOverlayController` 参考 | 不直接迁入 |
| `LLM_Agent Session + WSServer` | Pixel Soul Cloud 初版 | 重构为服务入口 |
| `ASREngine + Qwen3ASRBackend` | Cloud ASR Service | 封装复用 |
| `SileroVADAdapter` | Cloud VAD Service | 直接复用或轻封装 |

## 直接复用 / 需要封装 / 需要重构 / 暂时冻结

### 直接复用

- `LLM_Agent/silero_vad_adapter.py` 的 VAD 实现思路和参数基线。
- `LLM_Agent/asr_engine.py` 的 backend 抽象。
- `ai_robot/components/wifi` 中 NVS 凭据保存、连接状态查询、AP 配网基础逻辑。
- `ai_robot/components/audio` 中音频格式、codec read/write 和状态枚举设计。

### 需要封装

- `wifi_prov_*` 需要包成 `NetworkService`。
- `audio_input_*` 需要包成 `AudioCaptureService`。
- `audio_output_*` 需要包成 `AudioPlaybackService`。
- `cloud_*` 和 `audio_stream_task_*` 需要包成 `CustomCloudAIClient`。
- `LLM_Agent/ws_server.py` 与 `audio_session.py` 需要包成正式 Cloud App 入口。

### 需要重构

- `ai_robot/main/demo/speech_demo.c`：只能作为验证流程参考，不能作为新项目入口。
- `ai_robot/components/cloud/cloud_protocol.*`：需对齐 `docs/CLOUD_PROTOCOL.md` 的 v0.5 AI Footer 协议。
- `LLM_Agent/audio_session.py`：需要抽出协议层、ASR/VAD/session 边界，避免 WebSocket 服务和业务状态继续混在一起。
- `LLM_Agent/demo/*`：实验脚本未随当前压缩包归档；如后续补充，应重构为 `LLMService` / `TTSService` 才能进入主链路。

### 暂时冻结

- P0 不接完整 WakeNet。
- P0 不做流式 LLM/TTS。
- P0 不迁移旧 Demo 式 `speech_demo_run()` 主流程。
- P0 不做复杂 AGC。
- 不把旧 HTTP/WS 协议原样搬进 v0.5，必须适配 `AI Footer / ChatOverlay` 协议。

## 风险与后续动作

| 风险 | 等级 | 处理动作 |
|---|---:|---|
| 旧 Demo 流程与 v0.5 架构耦合冲突 | 高 | 只迁移服务能力，不迁移 Demo 主循环 |
| 旧 ASR 协议与 AI Footer 协议不一致 | 高 | 先更新 `CustomCloudAIClient` 协议适配层 |
| 音频输入/输出共享 codec/I2S | 高 | 由 `AudioService` 统一仲裁录音、播放、TTS |
| ASR 模型依赖重，部署门槛高 | 中高 | P0 保留 MockAI，P3 再接真实 Cloud ASR |
| EventBus payload 生命周期风险 | 中 | Chat 文本事件接入前改固定 payload 或深拷贝 |
| AGC 参数扩大调试变量 | 中 | 先固定已验证 16k/mono/16bit + 30dB + x4 基线 |

下一步建议：

1. Day 4 优先迁移 `NetworkService`，只接 Wi-Fi 状态和 Info 页显示。
2. Day 5 再迁移 `AudioCaptureService`，保持 `16000 Hz / 1ch / 16-bit PCM`。
3. Day 6 之后再把 `CustomCloudAIClient` 对齐当前 `docs/CLOUD_PROTOCOL.md`。
4. 真实 ASR/LLM/TTS 接入前，先保留 MockAIClient，保证 UI 和交互稳定。

