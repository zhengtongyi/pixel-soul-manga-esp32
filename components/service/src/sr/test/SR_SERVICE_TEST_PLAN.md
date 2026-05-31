# SRService TDD 测试计划

## 1. 测试目标

本测试计划只验证 `SRService` 模块自身的公开行为和可观察输出。

测试对象：

```text
components/service/include/sr_service.h
components/service/src/sr/sr_service.c
```

公开输入：

```text
- sr_service_start()
- sr_service_set_active()
- sr_service_stop()
- sr_service_get_snapshot()
- sr_service_config_t.audio_tx_ringbuf
```

公开输出：

```text
- SR_SERVICE_EVENT_WAKE_WORD
- SR_SERVICE_EVENT_ERROR
- sr_service_snapshot_t
- shared audio_tx_ringbuf 中可读出的 AFE mono PCM
- 串口日志中的 CASE / RESULT / REASON
```

## 2. TDD 原则

```text
- 一次只写一个测试项。
- 每个测试项只验证一个公开行为。
- 不测试 private/static 函数。
- 不断言 feed/detect 内部调用次数。
- 不把 WebSocket JSON/session/turn 业务放进 SR 测试。
```

## 3. 测试脚本组织

测试脚本固定放在：

```text
components/service/src/sr/test/
  SR_SERVICE_TEST_PLAN.md
  test_sr_service.c
  test_01_start_listening.py
  test_02_wake_writes_shared_ringbuf.py
```

环境约束：

```text
- Python 测试脚本在 Windows PowerShell 运行，不在 WSL 中运行。
- build / flash / monitor 使用 Windows PowerShell + ESP-IDF v5.5.3 环境。
- SR 测试依赖实机麦克风和 WakeNet 模型，默认不作为 unit test 自动运行。
```

统一输出格式：

```text
CASE: <case id>
RESULT: PASS / FAIL
REASON: <失败原因，成功时可为空>
```

## 4. Tracer Bullet 顺序

### T01 start listening

脚本：

```text
test_01_start_listening.py
```

行为描述：

```text
给定 AudioService 和 SRService 可初始化，
当设备运行 TEST_SR_SERVICE_SMOKE_ENABLED，
则 SRService 进入 LISTENING，wake_ready=true，AudioService input active。
```

预期结果：

```text
- 串口出现 TEST_SR_SERVICE: PASS。
- snapshot.state == SR_SERVICE_STATE_LISTENING。
- snapshot.wake_ready == true。
- audio_service_is_input_active() == true。
```

### T02 wake + VAD speech writes shared ringbuf

脚本：

```text
test_02_wake_writes_shared_ringbuf.py
```

行为描述：

```text
给定 SRService 配置了 shared audio_tx_ringbuf，
当 WakeNet 检测到唤醒词，
则 SRService 触发 WAKE_WORD，并在唤醒后仅把 VAD_SPEECH 的 AFE mono PCM 写入 shared audio_tx_ringbuf。
```

预期结果：

```text
- 串口出现 SR wake event。
- 唤醒前 ringbuf 不写 PCM。
- 唤醒后继续说测试语音，VAD_SPEECH 时 ringbuf filled bytes > 0。
- PCM 写入点来自 sr_detect_task 的 AFE fetch result，不来自 sr_feed_task 的 raw TDM input。
```

### T03 VAD upload gate static

脚本：

```text
test_03_vad_upload_gate_static.py
```

行为描述：

```text
给定 SRService 使用 ESP-SR AFE，
则 AFE VAD 必须启用 VAD_MODE_0，speech 最小 100ms，silence/noise 最小 800ms；
写 shared audio_tx_ringbuf 前必须满足 SR_RUN_STREAMING，并由 VAD/RMS gate 决定是否上传。
```

预期结果：

```text
- 源码中不存在 afe_cfg->vad_init = false。
- VAD 配置为 VAD_MODE_0 / 100ms / 800ms。
- VAD_SPEECH 是上传起点；VAD_SILENCE 只能由 RMS EMA 桥接策略短暂放行。
```

### T05 VAD RMS EMA bridge static

脚本：

```text
test_05_vad_upload_hangover_static.py
```

行为描述：

```text
给定 SRService 已进入 STREAMING，
当 ESP-SR VAD 从 VAD_SPEECH 切到 VAD_SILENCE，
则 SRService 应至少桥接 200ms；
如果 RMS EMA 仍高于阈值，则最多桥接到 800ms；
低于阈值或超过 800ms 后停止写 shared audio_tx_ringbuf。
```

预期结果：

```text
- 不再使用固定 400ms hangover。
- VAD_SPEECH 一定上传并刷新 last_vad_speech_ms。
- VAD_SILENCE 只在 upload_active、RMS EMA 和最大桥接时间同时满足时上传。
```

## 5. 后续可选测试

```text
T04 active pause clears ringbuf
T06 WebSocketTask enabled 后能从同一个 audio_tx_ringbuf 发出 binary frame
```

T06 属于 SR + WebSocketTask 组合 smoke，不放进 SRService 单模块默认测试。后续如果新增独立会话业务模块，应迁移到 session 模块测试计划。
