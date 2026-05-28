# SRService TDD 测试计划

## 1. 测试目标

本测试计划只验证 `SRService` 模块自身的公开行为和可观察输出。

测试对象：

```text
components/service/include/sr_service.h
components/service/src/sr/sr_service.c
components/service/src/sr/sr_service_helpers.c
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

### T02 wake writes shared ringbuf

脚本：

```text
test_02_wake_writes_shared_ringbuf.py
```

行为描述：

```text
给定 SRService 配置了 shared audio_tx_ringbuf，
当 WakeNet 检测到唤醒词，
则 SRService 触发 WAKE_WORD，并在唤醒后向 shared audio_tx_ringbuf 写入 AFE mono PCM。
```

预期结果：

```text
- 串口出现 SR wake event。
- 唤醒前 ringbuf 不写 PCM。
- 唤醒后 ringbuf filled bytes > 0。
- PCM 写入点来自 sr_detect_task 的 AFE fetch result，不来自 sr_feed_task 的 raw TDM input。
```

## 5. 后续可选测试

```text
T03 active pause clears ringbuf
T04 ringbuf full drops frame without blocking detect task
T05 WebSocketTask enabled 后能从同一个 audio_tx_ringbuf 发出 binary frame
```

T05 属于 SR + WebSocketTask 组合 smoke，不放进 SRService 单模块默认测试。后续如果新增独立会话业务模块，应迁移到 session 模块测试计划。
