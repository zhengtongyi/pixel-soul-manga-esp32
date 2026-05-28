# WebSocketTask TDD 测试计划

## 1. 测试目标

本测试计划只验证 `WebSocketTask` 模块自身的公开行为。

测试对象：

```text
components/service/include/websocket_task.h
components/service/src/websocket/websocket_task.c
```

测试不关心内部函数是否被调用，只通过公开接口和可观察结果判断行为是否正确：

```text
public input:
  - websocket_task_create()
  - websocket_task_start()
  - websocket_task_notify_connect()
  - websocket_task_send_json()
  - websocket_task_set_audio_tx_enabled()
  - websocket_task_close()
  - tx_queue
  - audio_tx_ringbuf

public output:
  - mock WebSocket server 收到的 text / binary frame
  - rx_queue 收到的 WEBSOCKET_RX_JSON / WEBSOCKET_RX_CLOSED / WEBSOCKET_RX_ERROR
  - audio_rx_ringbuf 读出的 binary bytes
  - websocket_task_get_state()
  - websocket_task_get_last_error()
```

## 2. TDD 原则

本模块测试按 tracer bullet 方式推进。

规则：

```text
- 一次只写一个测试脚本。
- 一个脚本只验证一个公开行为。
- 先让当前脚本失败，再写最小代码让它通过。
- 当前脚本通过后，才进入下一个脚本。
- 不批量先写完所有测试。
- 不测试 private/static 函数。
- 不通过内部调用次数判断行为。
```

避免的测试方式：

```text
- 不直接测试 websocket_tx_queue_get()
- 不直接测试 websocket_audio_tx_ringbuf_get()
- 不直接测试 websocket_recv_once()
- 不直接测试 websocket_recv_frame()
- 不断言内部 switch 分支调用次数
- 不把业务 JSON 语义放进测试
```

## 3. 测试脚本组织

测试环境约束：

```text
- Python mock server 在 Windows PowerShell 运行，不在 WSL 中运行。
- TDD Python 测试脚本在 Windows PowerShell 运行。
- flash / monitor 使用 Windows PowerShell + ESP-IDF v5.5.3 环境。
- TEST_WEBSOCKET_TASK_URI 必须配置为 Windows 主机局域网 IPv4，例如 ws://<Windows IPv4>:8765/ws。
```

建议目录：

```text
components/service/src/websocket/test/
  WEBSOCKET_TASK_TEST_PLAN.md
  common/
    ws_mock_server.py
    device_case_runner.py
    websocket_task_test_case.h
    websocket_task_test_case.c
  test_01_connect_and_send_json.py
  test_02_recv_json.py
  test_03_timeout_keeps_connection.py
  test_04_send_binary_when_audio_enabled.py
  test_05_recv_binary_to_audio_ringbuf.py
  test_06_close_and_error_disconnect.py
```

说明：

```text
common/ws_mock_server.py
  - PC 侧 mock WebSocket server
  - 支持记录 text / binary frame
  - 支持主动发送 text / binary frame
  - 支持保持静默
  - 支持正常 close
  - 支持异常断链

common/device_case_runner.py
  - 触发设备侧指定 case
  - 读取串口日志或测试输出
  - 判断 PASS / FAIL

common/websocket_task_test_case.c/.h
  - 设备侧最小测试入口
  - 只创建 WebSocketTask 所需 queue/ringbuf
  - 不接入外部业务模块
  - 每个 case 只暴露一个可观察行为
```

统一输出格式：

```text
CASE: <case id>
RESULT: PASS / FAIL
REASON: <失败原因，成功时可为空>
```

## 4. Tracer Bullet 顺序

### T01 connect and send JSON

脚本：

```text
test_01_connect_and_send_json.py
```

行为描述：

```text
给定 mock server 正常监听，
当 WebSocketTask 收到 notify 并发送 JSON，
则 mock server 收到同样内容的 WebSocket text frame。
```

测试步骤：

```text
1. 启动 mock server，监听 ws://<host>:8765/ws。
2. 设备侧创建 tx_queue、rx_queue、audio_tx_ringbuf、audio_rx_ringbuf。
3. 设备侧调用 websocket_task_create()。
4. 设备侧调用 websocket_task_start()。
5. 设备侧调用 websocket_task_notify_connect()。
6. 等待 mock server 记录连接建立。
7. 设备侧调用 websocket_task_send_json()，payload 为 {"type":"ping"}。
8. mock server 等待一个 text frame。
```

预期结果：

```text
- mock server 收到 text frame。
- text payload 等于 {"type":"ping"}。
- mock server 没有收到 binary frame。
- websocket_task_get_state() 返回 WS_STATE_CONNECTED。
```

最小通过意义：

```text
这个测试打通 notify -> connect -> tx_queue -> text frame send 的最小链路。
```

---

### T02 recv JSON

脚本：

```text
test_02_recv_json.py
```

行为描述：

```text
给定 WebSocketTask 已连接，
当 mock server 发送 WebSocket text frame，
则设备侧 rx_queue 收到 WEBSOCKET_RX_JSON，且 payload 原样一致。
```

测试步骤：

```text
1. 启动 mock server。
2. 设备侧启动 WebSocketTask 并 notify connect。
3. 等待连接建立。
4. mock server 发送 text frame：{"type":"hello"}。
5. 设备侧从 rx_queue 读取 websocket_rx_item_t。
```

预期结果：

```text
- rx_queue 收到 item。
- item.type == WEBSOCKET_RX_JSON。
- item.len 等于 text payload 长度。
- item.data 等于 {"type":"hello"}。
- websocket_task_get_state() 返回 WS_STATE_CONNECTED。
```

最小通过意义：

```text
这个测试打通 WebSocket text frame recv -> rx_queue 的最小链路。
```

---

### T03 timeout keeps connection

脚本：

```text
test_03_timeout_keeps_connection.py
```

行为描述：

```text
给定 WebSocketTask 已连接，
当 mock server 保持静默超过多个 recv timeout 周期，
则 WebSocketTask 不投递 closed/error，且连接仍可继续收发。
```

测试步骤：

```text
1. 启动 mock server。
2. 设备侧启动 WebSocketTask 并 notify connect。
3. 等待连接建立。
4. mock server 保持静默 1 秒。
5. 设备侧检查 rx_queue 没有 WEBSOCKET_RX_CLOSED / WEBSOCKET_RX_ERROR。
6. 设备侧调用 websocket_task_send_json()，payload 为 {"type":"after_timeout"}。
7. mock server 等待 text frame。
```

预期结果：

```text
- 静默期间 rx_queue 不收到 WEBSOCKET_RX_CLOSED。
- 静默期间 rx_queue 不收到 WEBSOCKET_RX_ERROR。
- 静默后 mock server 仍能收到 {"type":"after_timeout"} text frame。
- websocket_task_get_state() 返回 WS_STATE_CONNECTED。
```

最小通过意义：

```text
这个测试确认 recv timeout 不是连接断开。
```

---

### T04 send binary when audio enabled

脚本：

```text
test_04_send_binary_when_audio_enabled.py
```

行为描述：

```text
给定 WebSocketTask 已连接且 audio tx enabled，
当外部向 audio_tx_ringbuf 写入 bytes，
则 mock server 收到相同内容的 WebSocket binary frame。
```

测试步骤：

```text
1. 启动 mock server。
2. 设备侧启动 WebSocketTask 并 notify connect。
3. 等待连接建立。
4. 设备侧调用 websocket_task_set_audio_tx_enabled(true)。
5. 设备侧向 audio_tx_ringbuf 写入 bytes：00 01 02 03 04 05。
6. mock server 等待 binary frame。
```

预期结果：

```text
- mock server 收到 binary frame。
- binary payload 等于 00 01 02 03 04 05。
- mock server 不把该 payload 记录为 text frame。
- websocket_task_get_state() 返回 WS_STATE_CONNECTED。
```

最小通过意义：

```text
这个测试打通 audio_tx_ringbuf -> binary frame send 的最小链路。
```

---

### T05 recv binary to audio ringbuf

脚本：

```text
test_05_recv_binary_to_audio_ringbuf.py
```

行为描述：

```text
给定 WebSocketTask 已连接，
当 mock server 发送 WebSocket binary frame，
则设备侧可以从 audio_rx_ringbuf 读出相同 bytes。
```

测试步骤：

```text
1. 启动 mock server。
2. 设备侧启动 WebSocketTask 并 notify connect。
3. 等待连接建立。
4. mock server 发送 binary bytes：10 11 12 13。
5. 设备侧从 audio_rx_ringbuf 读取 bytes。
6. 设备侧检查 rx_queue 没有收到 WEBSOCKET_RX_JSON。
```

预期结果：

```text
- audio_rx_ringbuf 读出 bytes 等于 10 11 12 13。
- rx_queue 不收到 WEBSOCKET_RX_JSON。
- websocket_task_get_state() 返回 WS_STATE_CONNECTED。
```

最小通过意义：

```text
这个测试打通 WebSocket binary frame recv -> audio_rx_ringbuf 的最小链路。
```

---

### T06 close and error disconnect

脚本：

```text
test_06_close_and_error_disconnect.py
```

行为描述：

```text
给定 WebSocketTask 已连接，
当 peer 正常 close 或连接异常断开，
则设备侧分别收到 closed/error，并回到 disconnected。
```

测试步骤：

```text
1. 子场景 A：peer close。
2. 启动 mock server。
3. 设备侧启动 WebSocketTask 并 notify connect。
4. mock server 发送 close frame 并正常关闭连接。
5. 设备侧从 rx_queue 读取 item。
6. 检查 state。
7. 子场景 B：transport error。
8. 重新启动 WebSocketTask 或重新 notify 建立连接。
9. mock server 强制断开底层连接，不发送 close frame。
10. 设备侧从 rx_queue 读取 item。
11. 检查 state。
```

预期结果：

```text
子场景 A：
- rx_queue 收到 WEBSOCKET_RX_CLOSED。
- websocket_task_get_state() 返回 WS_STATE_DISCONNECTED。

子场景 B：
- rx_queue 收到 WEBSOCKET_RX_ERROR。
- item.error 非 ESP_OK。
- websocket_task_get_state() 返回 WS_STATE_DISCONNECTED。
```

最小通过意义：

```text
这个测试确认 close/error 统一收口到 disconnected，外部可以观察到断开原因。
```

## 5. Backlog：通过 tracer 后再补的边界测试

以下测试暂不在第一轮 TDD 中批量实现。

只有当前 6 个 tracer 全部通过后，再按需要逐个添加。

### B01 audio disabled should not send binary

脚本：

```text
test_b01_audio_disabled_should_not_send_binary.py
```

行为：

```text
audio tx disabled 时，写入 audio_tx_ringbuf 不会发送 binary frame。
```

### B02 no auto reconnect

脚本：

```text
test_b02_no_auto_reconnect.py
```

行为：

```text
close/error 后保持 disconnected，不会自动产生新连接；再次 notify 后才重连。
```

### B03 close control interrupts streaming

脚本：

```text
test_b03_close_control_interrupts_streaming.py
```

行为：

```text
audio 正在持续发送时，websocket_task_close() 能关闭连接，后续不再发送 binary。
```

### B04 oversized text returns error

脚本：

```text
test_b04_oversized_text_returns_error.py
```

行为：

```text
超过 WEBSOCKET_TASK_JSON_MAX_LEN 的 text frame 不投递 JSON，而是投递 error 并断开。
```

### B05 oversized binary returns error

脚本：

```text
test_b05_oversized_binary_returns_error.py
```

行为：

```text
超过 WEBSOCKET_TASK_RECV_BUFFER_SIZE 的 binary frame 不写入 audio_rx_ringbuf，而是投递 error 并断开。
```

### B06 rx queue full returns error

脚本：

```text
test_b06_rx_queue_full_returns_error.py
```

行为：

```text
rx_queue 满时无法投递 text frame，模块投递 error 并断开。
```

### B07 audio rx ringbuf full returns error

脚本：

```text
test_b07_audio_rx_ringbuf_full_returns_error.py
```

行为：

```text
audio_rx_ringbuf 空间不足时，binary 下行失败，模块投递 error 并断开。
```

### B08 streaming does not starve recv

脚本：

```text
test_b08_streaming_does_not_starve_recv.py
```

行为：

```text
持续 audio uplink 时，server 下发 text frame 仍能进入 rx_queue。
```

## 6. 推荐执行节奏

TDD 执行顺序：

```text
1. 写 test_01_connect_and_send_json.py
2. 运行，确认失败原因是目标行为未满足
3. 写最小实现或修正实现
4. 再运行，直到 test_01 PASS
5. 写 test_02_recv_json.py
6. 重复 RED -> GREEN
7. 直到 test_06 PASS
8. 再从 Backlog 挑一个边界行为继续 RED -> GREEN
```

每次只允许一个当前 in-progress 脚本。

## 7. 第一轮通过标准

第一轮 TDD 只要求 6 个 tracer 通过：

```text
test_01_connect_and_send_json.py PASS
test_02_recv_json.py PASS
test_03_timeout_keeps_connection.py PASS
test_04_send_binary_when_audio_enabled.py PASS
test_05_recv_binary_to_audio_ringbuf.py PASS
test_06_close_and_error_disconnect.py PASS
```

通过后才能说：

```text
WebSocketTask 的模块级最小可用链路成立。
```

不能因为第一轮通过就认为所有边界可靠，边界可靠性由 Backlog 测试逐个补齐。
