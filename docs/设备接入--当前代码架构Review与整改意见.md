# 设备接入--当前代码架构Review与整改意见

## 1. Review 依据和范围

本次 Review 基于以下两份架构与执行计划文档：

```text
docs/设备接入--App与Service逻辑架构梳理.md
docs/设备接入--分阶段架构重构执行计划.md
```

Review 范围聚焦当前设备侧主链路：

```text
components/bsp
components/service
components/app_application
```

评估目标是确认当前代码是否符合以下长期边界：

```text
BSP:
  只提供板级资源、pin map、I2C/I2S/SPI/LCD bus、GPIO resource、外接芯片地址和 enable pin。

Service:
  只提供外接芯片能力、资源租约、任务模型、snapshot 和 event。

AppCore:
  作为唯一产品状态机，解释 Button/SR/AI/Data 事件并编排 Service。

UI:
  只渲染 AppCore 给出的 view model，不直接做业务决策。
```

本次只做静态代码 Review 和整改建议整理，未运行构建、host tests 或实机 smoke。

## 2. 总体结论

当前代码已经明显向目标架构收敛，不再是执行计划中最初描述的旧状态。

已经完成或基本完成的收敛点：

```text
1. SHTC3 / PCF85063 / audio_codec 已从 BSP 目录迁入 Service 私有实现目录。
2. BSP 已新增 bsp_board / bsp_i2c / bsp_i2s / bsp_gpio 等资源 API。
3. SensorService / TimeService 已基于 BSP board config 和 bsp_i2c 初始化外接芯片。
4. AudioService 已成为 audio_codec 之上的 input/output facade。
5. AudioService 已从业务 owner enum 收敛为 input/output token 租约模型，不再暴露 SR / TEST / AI 等 owner。
6. AIService public API 已去掉 fixed record / hold record 默认接口。
7. AIService 已拆出 ai_service_worker.c / ai_service_worker.h。
8. SRService 默认配置启用 wake_word 和 VAD，AppCore 启动时按默认配置启动真实 SR 主链路。
9. AppCore 已拆出 app_input_policy / app_ai_flow / app_data_flow / app_nav_flow / app_game_flow。
10. KEY 已不再进入 AIService 对话录音/取消逻辑，回归页面和 Game/Info 策略。
11. app_ui public API 已改为接收 app_view_models.h 中的 view model，而不是直接接收 Service snapshot。
12. PageManager 已基本收敛为页面生命周期和导航，不再直接持有 Game merit 业务状态。
13. 本次扫描未发现 components 下存在 agent_session_key / API Key / Bearer token 等明显敏感字段暴露。
```

但当前代码仍未完全符合最终架构，主要差距集中在：

```text
1. BSP 仍保留 audio_board 对 ES7210 / ES8311 codec 初始化能力，Service 仍依赖这个 BSP 业务接口。
2. AppCore 仍直接 include / 调用 BSP I2C 初始化。
3. AIService 初始 activate 过程中仍会发布 active=true + IDLE，状态语义未完全收敛。
4. ai_service_worker.c 虽已拆文件，但仍直接读写 s_ai.snapshot，worker/controller 边界还不纯。
5. Footer / ChatOverlay 仍是 controller 直接操作 footer bar，不是完整 footer view model projection。
6. Info model 仍未展示真实 AI / SR / Mic 状态。
7. Service CMake 仍把 network 私有目录作为 public include 暴露。
8. 超过 120 秒无回复 timeout 要求当前默认满足，但配置入口缺少上限钳制。
```

总体判断：

```text
当前代码已经达到“阶段 2 部分完成 + 阶段 3 主链路基本完成 + 阶段 4/5 部分完成 + 阶段 6 文件拆分已开始”的状态。

但距离最终完成定义仍有若干边界和语义问题，不能认为已经完全符合架构要求。
```

## 3. 符合项明细

### 3.1 BSP resource API 已建立

当前存在：

```text
components/bsp/include/bsp_board.h
components/bsp/include/bsp_gpio.h
components/bsp/include/bsp_i2c.h
components/bsp/include/bsp_i2s.h
components/bsp/include/bsp_pins.h
components/bsp/src/bsp_board.c
components/bsp/src/bsp_gpio.c
components/bsp/src/bsp_i2c.c
components/bsp/src/bsp_i2s.c
```

`bsp_board_config_t` 已提供：

```text
I2C pin / port / freq / timeout
I2S pin
PA_EN
BOOT / KEY GPIO
Display pin
ES8311 / ES7210 / SHTC3 / PCF85063 address
Audio default format
Sensor / time board config
```

这符合“BSP 提供 board config、pin、bus、GPIO 和外接芯片地址”的方向。

### 3.2 SHTC3 / PCF85063 已迁入 Service

当前外接芯片 driver 位置：

```text
components/service/src/sensor/shtc3.c
components/service/src/sensor/shtc3.h
components/service/src/time/pcf85063.c
components/service/src/time/pcf85063.h
```

`SensorService` 和 `TimeService` 已通过：

```text
bsp_board_get_config()
bsp_i2c_bus_init()
bsp_i2c_bus_get()
```

获取资源后初始化外接芯片，AppCore 不直接感知 SHTC3 / PCF85063 driver。

该方向符合 Service 接管外接芯片能力的要求。

### 3.3 AudioService input/output facade 已基本符合目标

当前 `audio_service.h` 对外只暴露 input/output 两组核心接口：

```text
audio_service_start_input(&config, &input_token)
audio_service_read_input(input_token, ...)
audio_service_stop_input(&input_token)

audio_service_start_output(&config, &output_token)
audio_service_write_output(output_token, ...)
audio_service_stop_output(&output_token)
audio_service_set_volume(output_token, volume)
```

并提供：

```text
input_active
output_active
snapshot
input rms / peak
volume
full duplex state
```

AudioService 不再暴露业务 owner enum，SR/AI/TEST 等身份留在各业务模块内部，AudioService 只校验当前资源 token。

### 3.4 SRService 已接管麦克风 turn PCM 主链路

当前 `SRService` 默认：

```text
enable_wake_word = true
enable_vad = true
```

并且具备：

```text
input token lease
pre-roll buffer
turn buffer
max_record_ms
max_bytes
playback_guard
interrupt confirm
sr_service_take_turn_audio()
sr_service_release_turn_audio()
```

AppCore 中 `app_ai_flow.c` 通过：

```text
sr_service_take_turn_audio()
ai_service_submit_pcm_turn()
sr_service_release_turn_audio()
```

把完整 SR turn 提交给 AIService，符合“SRService 是唯一麦克风 turn PCM owner”的方向。

### 3.5 KEY 已不再参与 AIService 对话逻辑

当前 `app_input_policy.c` 中：

```text
KEY 始终回归页面逻辑。
Info 页 VERY_LONG_PRESS 用于 Wi-Fi reset/provisioning。
Game 页 KEY 行为交给 app_game_flow。
```

没有发现 KEY single/long/hold 再调用：

```text
ai_service_cancel()
ai_service_record_and_submit_turn()
ai_service_record_hold_start()
ai_service_record_hold_stop()
```

这符合最新决策：

```text
取消 AIService 的 KEY 按键逻辑，仅保留 SR 简化逻辑。
```

### 3.6 AppCore flow 已开始按业务域拆分

当前存在：

```text
components/app_application/src/app_flow/app_input_policy.c
components/app_application/src/app_flow/app_ai_flow.c
components/app_application/src/app_flow/app_data_flow.c
components/app_application/src/app_flow/app_nav_flow.c
components/app_application/src/app_flow/app_game_flow.c
```

职责已经比单一 `app_core.c` 清晰：

```text
app_input_policy: BOOT / KEY 解释。
app_ai_flow: SR event -> AIService，AIService event -> SR/UI。
app_data_flow: Sensor / Time / Network snapshot -> UI model。
app_nav_flow: 页面导航和刷新。
app_game_flow: Game 业务状态。
```

`app_core.c` 当前主要保留 init、callback bridge、event loop、dispatch，符合阶段 4 的主要方向。

### 3.7 UI service snapshot 依赖已部分收敛为 view model

当前存在：

```text
components/app_application/include/app_view_models.h
```

并定义：

```text
app_status_model_t
app_home_model_t
app_info_model_t
app_game_model_t
```

`app_ui.h` 对外接口为：

```text
app_ui_set_status_model()
app_ui_set_home_model()
app_ui_set_info_model()
app_ui_set_game_model()
```

`app_data_flow.c` 负责读取 Service snapshot 并构造 view model，UI public API 不再直接暴露 `network_snapshot_t / sensor_snapshot_t / time_snapshot_t`。

## 4. 不符合项与整改意见

### 4.1 P0：BSP 仍保留 ES7210 / ES8311 codec 初始化能力

涉及文件：

```text
components/bsp/include/audio_board.h
components/bsp/src/audio/audio_board.c
components/service/src/audio/audio_codec.c
```

当前问题：

`audio_codec.c` 已迁入 Service，但仍 include BSP 的 `audio_board.h`，并调用：

```text
audio_board_bus_init()
audio_board_adc_init_with_config()
audio_board_dac_init()
audio_board_bus_set_enabled()
```

同时 `audio_board.c` 仍直接 include 并使用：

```text
es7210_adc.h
es8311_codec.h
esp_codec_dev_defaults.h
audio_codec_new_i2c_ctrl()
es8311_codec_new()
es7210_adc_new()
esp_codec_dev_new()
```

这意味着 BSP 虽然不再包含 `audio_codec.c`，但仍实际拥有 ES7210 / ES8311 初始化和 codec device 创建能力。

违反原则：

```text
BSP 只提供 I2C/I2S bus、pin、address、PA_EN。
ES7210 / ES8311 初始化属于 AudioService / audio_codec backend。
```

整改建议：

```text
1. 将 audio_board 中 codec 设备创建能力迁到 Service 私有后端。
2. BSP 只保留：
   - bsp_i2c_bus_init/get
   - bsp_i2s_bus_init/get/set_enabled
   - bsp_board_get_config
   - bsp_gpio_set_level
   - PA_EN 基础 GPIO 控制
3. Service audio_codec 直接基于 BSP resource 创建 ES7210 / ES8311 codec dev。
4. 删除或降级 audio_board_dac_init / audio_board_adc_init 等 BSP public API。
5. audio_board.h 若短期保留，只能作为迁移壳，不应长期对 Service 暴露 codec init 能力。
```

验收要求：

```text
1. components/bsp/include 不再暴露 audio_board_dac_init / audio_board_adc_init 这类 codec 能力接口。
2. components/bsp/src 不再 include es7210_adc.h / es8311_codec.h。
3. components/service/src/audio/audio_codec.c 只依赖 bsp_board / bsp_i2c / bsp_i2s / bsp_gpio 等资源 API。
4. audio input smoke 和 AI playback smoke 通过。
5. 默认固件 build 通过。
```

### 4.2 P1：AppCore 仍直接初始化 BSP I2C bus

涉及文件：

```text
components/app_application/src/app_core.c
```

当前问题：

`app_core.c` include：

```text
bsp_i2c.h
```

并在启动时直接调用：

```text
bsp_i2c_bus_init()
```

违反原则：

```text
app_application -> service -> bsp
AppCore 应初始化 Service，不应直接初始化 BSP bus。
Service 在 init 时向 BSP 申请资源。
```

当前影响：

```text
1. AppCore 仍知道底层 I2C bus 的存在。
2. I2C 初始化责任分散在 AppCore、SensorService、TimeService、Audio codec backend 中。
3. 后续如果新增 bus owner 或 bus power policy，会让启动顺序更难判断。
```

整改建议：

```text
1. 删除 app_core.c 对 bsp_i2c.h 的 include。
2. 删除 app_core_start() 中的 bsp_i2c_bus_init()。
3. 保证 SensorService / TimeService / AudioService / DisplayService 各自 init 时调用 BSP resource API，且 BSP init 幂等。
4. 如果需要统一 board resource init，建议新增 Service 或 BoardResourceService，而不是由 AppCore 直接操作 BSP。
```

验收要求：

```text
1. app_application 不再 include bsp_i2c.h / i2c_bus.h / audio_board.h 等 BSP bus header。
2. Sensor / Time / Audio 初始化不退化。
3. 默认固件 build 通过。
4. 上电后 Home / Sensor / Time / Audio smoke 正常。
```

### 4.3 P1：AIService activate 仍短暂发布 active=true + IDLE

涉及文件：

```text
components/service/src/ai_service_worker.c
components/service/src/ai_service.c
components/service/include/ai_service.h
components/app_application/src/app_flow/app_ai_flow.c
```

当前问题：

`handle_activate()` 中在连接 cloud 前设置：

```text
snapshot.active = true
snapshot.state = AI_SERVICE_STATE_IDLE
last_message = "AI IDLE"
notify_event(AI_SERVICE_EVENT_IDLE)
```

随后 cloud hello / warmup 成功后才进入：

```text
AI_SERVICE_STATE_LISTENING
```

这与目标语义不完全一致：

```text
active=false + IDLE       -> AI 未激活。
active=true  + LISTENING  -> AI 已激活，等待 SR turn。
```

违反原则：

```text
IDLE 不应同时表达“未激活”和“已激活但连接/等待中”。
状态语义要少且稳定。
```

整改建议：

```text
1. activate 开始时不要发布 active=true + IDLE。
2. activate 连接中可使用：
   - active=true + THINKING + "Connecting..."
   或者
   - active=false + THINKING + "Connecting..."
   但要在文档中固定语义。
3. hello / wake warmup 成功后统一发布 active=true + LISTENING。
4. AI_SERVICE_EVENT_IDLE 仅用于 active=false + IDLE，或明确删除 UI 对 active=true idle 的处理。
5. app_ai_flow 收到 AI_SERVICE_EVENT_IDLE 时应按“会话未激活/关闭”处理，不应再作为 AI 已激活状态。
```

推荐状态流：

```text
activate requested
  -> THINKING / "Connecting..."
  -> LISTENING active=true

submit PCM turn
  -> THINKING
  -> SPEAKING / REPLY_TEXT
  -> LISTENING active=true

cancel current turn
  -> LISTENING active=true

end / deactivate
  -> IDLE active=false

fatal error
  -> ERROR active=false 或 ERROR active=true 后再 end，二选一并固定
```

验收要求：

```text
1. host test 覆盖 init / activate / submit / cancel / end 状态流。
2. 任何时刻不再出现 active=true + IDLE。
3. Footer 不再显示 "AI IDLE" 表示已激活等待状态。
4. SRService 对 AI state 的映射仍正常。
5. Full App voice flow smoke 通过。
```

### 4.4 P1：AIService worker/controller 文件已拆，但职责边界仍不纯

涉及文件：

```text
components/service/src/ai_service.c
components/service/src/ai_service_worker.c
components/service/src/ai_service_worker.h
```

当前现状：

`ai_service_worker.c` 已承担串行执行任务，包括：

```text
connect hello
send audio turn
recv result
playback
cancel
end
reconnect
```

但它同时直接访问和修改：

```text
s_ai.snapshot
s_ai.generation
s_ai.client
s_ai.queue
```

并直接调用：

```text
ai_service_notify_event()
ai_service_set_error()
ai_service_set_listening_state()
ai_service_set_state()
```

这说明当前只是“物理拆文件”，还不是最终设计中的“worker 纯串行执行器 + controller 唯一 snapshot/event owner”。

违反原则：

```text
worker 不应负责最终 snapshot 状态归属。
controller 应是唯一 snapshot/event owner。
worker 只回报执行结果和阶段事件。
```

整改建议：

短期可以接受当前实现继续验证主链路，但阶段 6 需要继续收敛：

```text
1. 定义 ai_worker_event_t / ai_worker_result_t。
2. worker 只发送内部事件：
   - CONNECTING
   - HELLO_OK
   - AUDIO_CHUNK
   - TURN_DONE
   - CANCEL_DONE
   - END_DONE
   - RECONNECT_REQUIRED
   - ERROR
3. ai_service.c controller 收到 worker event 后：
   - 检查 generation
   - 更新 snapshot
   - 决定 AIService public event
   - 通知 AppCore
4. worker 允许使用 ws_client / audio_service output，但不直接决定 public AI state。
5. s_ai.snapshot 不再被 worker 直接写入。
```

验收要求：

```text
1. ai_service_worker.c 不直接写 s_ai.snapshot。
2. ai_service_worker.c 不直接调用 ai_service_notify_event()。
3. stale generation drop 由 controller 统一执行。
4. cancel/end/reconnect/timeout 行为不退化。
5. AIService real cloud_new smoke 通过。
```

### 4.5 P1：Footer / ChatOverlay 尚未完全 view-model 化

涉及文件：

```text
components/app_application/src/app_flow/app_ai_flow.c
components/app_application/src/app_ui/chat/app_chat_overlay_event.c
components/app_application/src/app_ui/app_footer_bar.c
components/app_application/src/app_ui/app_footer_bar.h
components/app_application/include/app_view_models.h
```

当前现状：

Home / Info / Game 已使用 view model，但 AI Footer 仍通过 controller 直接调用：

```text
app_chat_overlay_controller_activate()
app_chat_overlay_controller_show_idle()
app_chat_overlay_controller_show_thinking()
app_chat_overlay_controller_show_speaking()
app_chat_overlay_controller_set_reply_text()
app_chat_overlay_controller_show_error()
```

ChatOverlay controller 再直接调用：

```text
app_footer_bar_set_ai_state()
app_footer_bar_set_ai_text()
app_footer_bar_set_error()
```

这比 UI 内部 mock 推进已经更好，但还不是最终的 Projection/View 模型。

违反原则：

```text
UI 只渲染 AppCore 给出的 view model。
Footer 应接收 app_footer_model_t，而不是由 controller 根据事件直接改 UI 状态。
```

整改建议：

```text
1. 在 app_view_models.h 中新增 app_footer_model_t。
2. app_ai_flow 根据 AIService snapshot / SRService snapshot 生成 footer model。
3. app_ui 增加 app_ui_set_footer_model()。
4. ChatOverlay 只保留渲染函数，不再承担 AI 状态控制语义。
5. app_footer_bar_set_ai_state/text/error 可以先降为 UI 内部函数，不作为 AppCore 直接调用接口。
```

推荐 model：

```c
typedef struct {
    bool visible;
    bool error;
    bool speaking;
    char state_text[32];
    char reply_text[128];
} app_footer_model_t;
```

验收要求：

```text
1. app_ai_flow 不再直接调用 app_footer_bar_*。
2. ChatOverlay 不再推进 AI 状态，只渲染 footer model。
3. Footer 能正确显示 Listening / Thinking / Speaking / Reply / Error / Done。
4. Full App voice flow smoke 通过。
```

### 4.6 P1：Info 页模型仍未展示真实 AI / SR / Mic 状态

涉及文件：

```text
components/app_application/include/app_view_models.h
components/app_application/src/app_flow/app_data_flow.c
components/app_application/src/app_ui/info/app_info_page.c
components/service/include/ai_service.h
components/service/include/sr_service.h
components/service/include/audio_service.h
```

当前现状：

`app_info_model_t` 只有：

```text
wifi_text
ip_text
ai_text
sensor_text
```

其中 `ai_text` 当前由网络状态推导：

```text
network connected -> Ready
provisioning -> Setup Wi-Fi
else -> Offline
```

这不能反映真实 AI / SR / Mic 状态。

违反要求：

分阶段计划中 Info 页最终应展示：

```text
AI status
SR status
Mic status
Network status
Time status
Sensor status
```

整改建议：

```text
1. 扩展 app_info_model_t：
   - network_status
   - ip_text
   - time_status
   - sensor_status
   - ai_status
   - sr_status
   - mic_status
2. app_data_flow 或后续 app_info_flow 读取：
   - network_service_get_snapshot()
   - time_service_get_snapshot()
   - sensor_service_get_snapshot()
   - ai_service_get_snapshot()
   - sr_service_get_snapshot()
   - audio_service_get_snapshot()
3. 在 AppCore flow 层完成 snapshot -> info model 转换。
4. UI info page 只渲染 model 字段。
```

验收要求：

```text
1. Info 页能显示 AI: IDLE/LISTENING/THINKING/SPEAKING/ERROR。
2. Info 页能显示 SR: LISTENING/SPEECH_ACTIVE/PLAYBACK_GUARD/PAUSED/ERROR。
3. Info 页能显示 Mic owner / input RMS / peak 或简化 Mic 状态。
4. UI 不直接 include Service header。
5. 实机切换 Info 页状态显示正确。
```

### 4.7 P2：Service CMake 公开暴露 network 私有 include 目录

涉及文件：

```text
components/service/CMakeLists.txt
components/service/src/network/*.h
```

当前问题：

`components/service/CMakeLists.txt` 中：

```text
INCLUDE_DIRS
    "include"
    "src/network"
```

这会让 `src/network` 下的内部 header 变成组件公开 include 路径。

违反原则：

```text
复杂 Service 可以有 private worker/header。
public header 不暴露内部任务模型。
```

整改建议：

```text
1. 将 "src/network" 改为 PRIV_INCLUDE_DIRS。
2. 或者调整 network_service.c 内部 include 路径，避免向下游公开 private header。
3. 确保 app_application 只能 include service/include 下的 public header。
```

验收要求：

```text
1. app_application 无法 include network_storage.h / network_portal.h 等内部 header。
2. 默认固件 build 通过。
3. Network provisioning smoke 不退化。
```

### 4.8 P2：旧 BSP 兼容接口仍未清理

涉及文件：

```text
components/bsp/include/i2c_bus.h
components/bsp/src/i2c_bus.c
components/bsp/include/audio_i2s.h
components/bsp/src/audio/audio_i2s.c
components/bsp/include/audio_board.h
components/bsp/src/audio/audio_board.c
components/bsp/CMakeLists.txt
```

当前现状：

`i2c_bus.c` 已是 `bsp_i2c_bus_init()` 的兼容壳，但仍作为 BSP public API 编译和暴露。

`audio_i2s` 仍作为 public header 暴露，并被 `bsp_i2s.h` 使用。

`audio_board` 问题更严重，仍承载 codec init 能力，已在 P0 单独列出。

整改建议：

```text
1. 短期保留 i2c_bus 兼容壳可以接受，但应标记为迁移期 API。
2. 确认没有外部模块 include i2c_bus.h 后删除。
3. audio_i2s 如只是 I2S bus helper，可改名或收敛到 bsp_i2s private 实现。
4. audio_board 应按 P0 拆除 codec 能力后再决定是否保留为 board resource helper。
```

验收要求：

```text
1. 全项目不再 include i2c_bus.h。
2. BSP public header 命名统一为 bsp_*。
3. 删除旧 API 后 build 通过。
```

### 4.9 P2：AI thinking timeout 缺少 120 秒上限钳制

涉及文件：

```text
components/service/include/ai_service.h
components/service/src/ai_service.c
components/service/src/ai_service_worker.c
```

当前现状：

默认值为：

```text
AI_SERVICE_DEFAULT_THINKING_TIMEOUT_MS = 60000
```

这低于 120 秒，默认路径满足“超过 120 秒无回复必须终止”的要求。

但 `ai_service_init()` 接受外部配置：

```text
config->thinking_timeout_ms
```

当前未看到明确上限钳制。如果后续配置传入超过 120000 ms，则可能违反产品约束。

整改建议：

```text
1. 新增 AI_SERVICE_MAX_THINKING_TIMEOUT_MS = 120000。
2. ai_service_init() 对 thinking_timeout_ms 做上限钳制。
3. timeout 后必须进入 ERROR 或 LISTENING/IDLE 的明确恢复路径，并通知 AppCore。
4. 日志记录 timeout，但不能输出敏感 session key。
```

验收要求：

```text
1. host test 覆盖 thinking_timeout_ms > 120000 时被钳制。
2. Cloud 无回复超过上限时 AIService 能终止等待。
3. Footer 显示短错误提示。
4. 后续可重新 LISTENING 或 end，系统不死等。
```

## 5. 建议整改顺序

基于当前代码已经推进过一部分阶段，建议不要完全按原阶段从头执行，而是按以下收尾优先级推进。

### 5.1 第一优先级：修正状态语义和 AppCore/BSP 直接依赖

任务：

```text
1. 修正 AIService activate 状态流，消除 active=true + IDLE。
2. 移除 app_core.c 直接 bsp_i2c_bus_init()。
3. 确认所有 Service init 自行通过 BSP resource 获取资源。
```

原因：

```text
这些问题直接影响产品状态机清晰度和单向依赖，是后续 UI / SR / AI 联调的基础。
```

验证：

```powershell
python -m unittest discover -s tools\host_tests -v

. 'C:\Espressif\tools\Microsoft.v5.5.3.PowerShell_profile.ps1'
idf.py build
```

实机：

```text
1. BOOT long activate 后 Footer 进入 Connecting/Listening，而不是 AI IDLE。
2. Wake word activate 后同样进入 Listening。
3. Sensor/Time/Audio 不因移除 AppCore I2C init 失效。
```

### 5.2 第二优先级：收敛 BSP audio_board 边界

任务：

```text
1. 将 ES7210 / ES8311 codec init 从 BSP audio_board 迁入 Service audio backend。
2. BSP 只保留 I2C/I2S/PA_EN/address。
3. Service audio_codec 只依赖 bsp_* resource API。
```

原因：

```text
这是当前最大架构边界残留。如果不处理，BSP 仍是“半个 AudioService”。
```

验证：

```text
1. audio input smoke 通过。
2. audio output / AI playback smoke 通过。
3. SRService start 正常持有 input_token。
4. Full App voice flow 不退化。
```

### 5.3 第三优先级：Footer 和 Info view model 完整化

任务：

```text
1. 新增 app_footer_model_t。
2. AI/SR/Audio snapshot -> footer/info model 转换放入 AppCore flow。
3. Info 页展示 AI / SR / Mic 真实状态。
4. ChatOverlay 降级为纯渲染或移除 controller 语义。
```

原因：

```text
Home/Info/Game 已经开始 view model 化，Footer 和 Info AI/SR/Mic 是剩余主要 UI projection 缺口。
```

验证：

```text
1. Info 页状态随 AI/SR/Mic 变化正确刷新。
2. Footer 状态随 AI event 正确刷新。
3. UI public API 不直接接收 Service snapshot。
```

### 5.4 第四优先级：AIService worker/controller 边界二次收敛

任务：

```text
1. worker 改为内部执行器，只产出 worker event/result。
2. ai_service.c 统一持有 snapshot/event/generation/stale drop。
3. cancel/end/reconnect/timeout 保持行为不退化。
```

原因：

```text
当前文件拆分已经完成，但职责拆分还没完全完成。建议在主链路稳定后执行，避免同时改行为和结构。
```

验证：

```text
1. AIService host tests 通过。
2. stale generation 测试通过。
3. real cloud_new smoke 通过。
4. full app smoke 通过。
```

### 5.5 第五优先级：清理兼容路径和 include 暴露

任务：

```text
1. 清理 i2c_bus.h / i2c_bus.c 兼容壳。
2. 收敛 audio_i2s public 暴露。
3. service CMake 中 src/network 改为 private include。
4. 全量检查 app_application 是否只依赖 Service public header。
5. 全量检查敏感字段不暴露。
```

验证：

```text
1. 默认构建通过。
2. host tests 通过。
3. grep 不再发现 agent_session_key / API Key / Bearer token 等敏感字段。
4. app_application 无法 include service private header。
```

## 6. 当前符合度对照表

| 架构要求 | 当前状态 | 结论 |
| --- | --- | --- |
| BSP 提供 board config / pin / bus / GPIO | 已有 bsp_board/bsp_i2c/bsp_i2s/bsp_gpio | 基本符合 |
| BSP 不承载外接芯片业务能力 | SHTC3/PCF85063/audio_codec 已迁出，但 audio_board 仍初始化 ES7210/ES8311 | 不完全符合 |
| Service 接管外接芯片能力 | Sensor/Time/Audio 大体已接管 | 基本符合 |
| AppCore 不直接操作 BSP | app_core.c 仍调用 bsp_i2c_bus_init | 不符合 |
| KEY 不参与 AIService 对话逻辑 | KEY 只走页面/Game/Info 策略 | 符合 |
| SRService 是唯一麦克风 turn PCM owner | SR 默认启用并持有 AudioService input token | 基本符合 |
| AIService 不直接录音 | public API 和 command 已无 record/hold | 符合 |
| AIService active=false+IDLE / active=true+LISTENING | activate 仍短暂 active=true+IDLE | 不完全符合 |
| AIService worker 是纯串行执行器 | 已拆文件，但 worker 仍写 snapshot/event | 不完全符合 |
| AppCore flow 拆分 | 已拆 input/ai/data/nav/game flow | 基本符合 |
| UI 只渲染 view model | Home/Info/Game 已模型化，Footer 未完全模型化 | 部分符合 |
| Info 展示完整运行状态 | 仍缺真实 AI/SR/Mic 状态 | 不完全符合 |
| 不暴露 agent_session_key / API Key | 本次 components 扫描未发现明显暴露 | 当前符合 |
| 超过 120 秒无回复必须终止 | 默认 60 秒符合，但配置缺上限钳制 | 部分符合 |

## 7. 建议新增/补充测试

### 7.1 AIService 状态语义测试

覆盖：

```text
init -> IDLE active=false
activate start -> THINKING/Connecting，不出现 active=true+IDLE
activate success -> LISTENING active=true
submit turn -> THINKING -> SPEAKING/REPLY_TEXT -> LISTENING
cancel -> LISTENING active=true
end -> IDLE active=false
timeout -> ERROR 或可恢复状态，且不超过 120s
```

### 7.2 App input policy 测试

覆盖：

```text
BOOT single -> nav next
BOOT double -> home
BOOT long inactive -> ai activate
BOOT long active -> ai deactivate
KEY on Game -> game flow
KEY on Info very long -> Wi-Fi reset/provisioning
KEY 不调用 ai_service_cancel / ai_service_submit / record/hold
```

### 7.3 SR/App AI flow 测试

覆盖：

```text
WAKE_WORD -> activate
SPEECH_START -> footer listening model
SPEECH_END -> take SR turn -> submit AI turn -> release
TIMEOUT 有 PCM -> submit
TIMEOUT 无 PCM -> 短错误提示
INTERRUPT -> cancel current turn
playback guard 抑制普通 VAD
```

### 7.4 UI projection 测试

覆盖：

```text
network/time/sensor snapshot -> status/home/info model
ai/sr/audio snapshot -> info model
AI event -> footer model
UI 页面不直接 include Service header
```

### 7.5 BSP/Service 边界测试

覆盖：

```text
Service 通过 BSP resource 初始化外接芯片
BSP init 幂等
移除 app_core I2C init 后 Sensor/Time/Audio 正常
BSP 不再 include es7210/es8311 driver header
```

## 8. 安全与敏感信息检查结论

本次静态扫描范围内，未发现以下字段在 `components` 代码中明显出现：

```text
agent_session_key
API_KEY
api_key
Authorization
Bearer
sk-
```

当前仍需保持的约束：

```text
1. 设备侧不得保存第三方 AI API Key。
2. 设备侧不得在日志、snapshot、AppEvent、UI 中暴露 agent_session_key。
3. cloud downlink 不应把 agent_session_key 传给设备侧。
4. 设备侧日志可以记录 session_id / turn_id，但不得记录云端内部敏感 session key。
5. 超过 120 秒无回复必须 timeout，并从等待状态恢复。
```

建议在最终验收阶段增加固定检查：

```powershell
# 示例方向，实际命令按项目脚本整理
grep / ripgrep agent_session_key, API_KEY, Authorization, Bearer, sk-
```

## 9. 最终整改完成定义

本轮 Review 认为，后续整改完成至少需要满足：

```text
1. app_application 不再直接 include / 调用 BSP bus API。
2. BSP 不再暴露 ES7210 / ES8311 codec init 能力。
3. Service audio backend 直接基于 bsp resource API 初始化 audio codec。
4. AIService 不再出现 active=true + IDLE。
5. AIService worker 不再直接写 public snapshot / public event。
6. Footer 使用 AppCore 生成的 footer view model。
7. Info 页展示真实 AI / SR / Mic / Network / Time / Sensor 状态。
8. service private include 不再通过 INCLUDE_DIRS 暴露给下游。
9. thinking timeout 有 120 秒上限钳制。
10. host tests 通过。
11. 默认固件 idf.py build 通过。
12. SR smoke 通过。
13. Full App voice flow smoke 通过。
14. 实机人工 checklist 通过。
15. 设备侧无第三方 AI API Key 和 agent_session_key 暴露。
```
