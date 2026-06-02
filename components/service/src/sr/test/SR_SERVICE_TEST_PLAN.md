# SRService TDD 测试计划

## 1. 测试目标

本测试计划只验证 `SRService` 模块自身的公开行为和可观察输出。

公开输入：

```text
sr_service_start()
sr_service_set_active()
sr_service_set_audio_publish_enabled()
sr_service_publish_voice_prefix()
sr_service_reset_wake()
sr_service_stop()
```

公开输出：

```text
SR_SERVICE_EVENT_WAKE_WORD
SR_SERVICE_EVENT_VOICE_ACTIVITY_START / END
SR_SERVICE_EVENT_ERROR
sr_service_snapshot_t
shared audio_tx_ringbuf 中可读出的 AFE mono PCM
串口日志中的 CASE / RESULT / REASON
```

## 2. TDD 原则

```text
- 一次只写一个测试项。
- 每个测试项只验证一个公开行为。
- 不测试 private/static 函数调用次数。
- 不把 WebSocket JSON、Session turn、云端 ASR/TTS 语义放进 SR 单模块测试。
```

## 3. 当前用例

### T01 start running

脚本：

```text
test_01_start_listening.py
```

行为描述：

```text
设备运行 TEST_SR_SERVICE_SMOKE_ENABLED 后，SRService 初始化 AudioService input、AFE、WakeNet，并进入 RUNNING。
```

预期结果：

```text
snapshot.state == SR_SERVICE_STATE_RUNNING
snapshot.wake_ready == true
audio_service_is_input_active() == true
```

### T02 wake + authorized voice writes shared ringbuf

脚本：

```text
test_02_wake_writes_shared_ringbuf.py
```

行为描述：

```text
WakeNet 命中后只发一次 WAKE_WORD；只有 wake_latched=true 且 audio_publish_enabled=true 时，SR 才把 AFE mono PCM 写入 shared audio_tx_ringbuf。
```

预期结果：

```text
唤醒前不写 PCM
audio_publish_enabled=false 时不写 PCM，但仍可产生 Voice Activity 事件
audio_publish_enabled=true 时持续写入 AFE mono PCM
```

### T03 VAD upload gate static

脚本：

```text
test_03_vad_upload_gate_static.py
```

行为描述：

```text
AFE VAD 必须启用 VAD_MODE_0，speech 最小 100ms，silence/noise 最小 800ms；写 ringbuf 只由 wake_latched 和 audio_publish_enabled 门控，不再把 voice_active/post-roll 塞进发布路径。
```

### T04 task yield static

脚本：

```text
test_04_sr_task_yield_static.py
```

行为描述：

```text
feed/detect task 在循环中主动让出调度，避免长期占用 CPU。
```

### T05 no publish post-roll static

脚本：

```text
test_05_vad_upload_hangover_static.py
```

行为描述：

```text
Audio Publish 不包含内部 post-roll 状态；关闭上传由 Session/App 通过 audio_publish_enabled 决定。
```

### T06 explicit vad_cache + pre-roll static

脚本：

```text
test_06_vad_cache_preroll_static.py
```

行为描述：

```text
SR 缓存 AFE vad_cache 和短 pre-roll，总上限 200ms；`sr_service_publish_voice_prefix()` 显式发布缓存，且不做 wake/audio_publish 状态判断。
```

### T07 Voice Activity static

脚本：

```text
test_07_voice_activity_playback_profile_static.py
```

行为描述：

```text
SR 暴露 VOICE_ACTIVITY_START / END；Voice Activity 使用 VAD+RMS，并由 `voice_activity_enabled` 控制是否运行。
```

### T08 TTS echo upload runner static

脚本：

```text
test_08_sr_tts_echo_upload_runner_static.py
```

行为描述：

```text
设备侧诊断 runner 可强制 latch wake 并打开 audio publish，用于验证 TTS-only 是否诱发上行。
```

### T09 detect pipeline static

脚本：

```text
test_09_detect_pipeline_static.py
```

行为描述：

```text
detect 固定按 Wake Detect -> Voice Detect -> Audio Publish 编排；未唤醒时跳过 Voice/Publish；SR 状态只保留运行诊断态。
```

## 4. 运行方式

静态测试：

```powershell
python components\service\src\sr\test\test_03_vad_upload_gate_static.py
python components\service\src\sr\test\test_04_sr_task_yield_static.py
python components\service\src\sr\test\test_05_vad_upload_hangover_static.py
python components\service\src\sr\test\test_06_vad_cache_preroll_static.py
python components\service\src\sr\test\test_07_voice_activity_playback_profile_static.py
python components\service\src\sr\test\test_08_sr_tts_echo_upload_runner_static.py
python components\service\src\sr\test\test_09_detect_pipeline_static.py
```

设备 smoke 仍需要 Windows PowerShell + ESP-IDF 环境和串口依赖，默认不作为纯 host 回归运行。
